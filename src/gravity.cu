#include "spiralwake.hpp"
#include <cuda_runtime.h>
#include <windows.h>
#include <GL/gl.h>
#include <cuda_gl_interop.h>
#include <cub/device/device_radix_sort.cuh>
#include <algorithm>
#include <stdexcept>
#include <cmath>

namespace spiralwake
{
namespace
{
using Key = unsigned long long;
constexpr int B = 128, levels = 22;
void ck(cudaError_t status)
{
    if (status != cudaSuccess)
        throw std::runtime_error(std::string("CUDA: ") + cudaGetErrorString(status));
}
template <class T> struct Array
{
    T* data{};
    void alloc(size_t n)
    {
        if (n)
            ck(cudaMalloc(&data, n * sizeof(T)));
    }
    ~Array()
    {
        if (data)
            cudaFree(data);
    }
    void upload(const std::vector<T>& x)
    {
        alloc(x.size());
        if (data)
            ck(cudaMemcpy(data, x.data(), x.size() * sizeof(T), cudaMemcpyHostToDevice));
    }
    std::vector<T> download(int n) const
    {
        std::vector<T> x(n);
        if (n)
            ck(cudaMemcpy(x.data(), data, n * sizeof(T), cudaMemcpyDeviceToHost));
        return x;
    }
};
struct Event
{
    cudaEvent_t e{};
    Event() { ck(cudaEventCreate(&e)); }
    ~Event() { cudaEventDestroy(e); }
    void mark(cudaStream_t stream) { ck(cudaEventRecord(e, stream)); }
};
struct Stream
{
    cudaStream_t s{};
    Stream() { ck(cudaStreamCreateWithFlags(&s, cudaStreamNonBlocking)); }
    ~Stream() { cudaStreamDestroy(s); }
};
__device__ Vec sub(Vec a, Vec b)
{
    return {a.x - b.x, a.y - b.y, a.z - b.z, 0};
}
__device__ float dot(Vec a, Vec b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
__device__ Vec scale(Vec a, float k)
{
    return {a.x * k, a.y * k, a.z * k, a.w * k};
}
__device__ Vec add(Vec a, Vec b)
{
    return {a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w};
}
struct Sum
{
    Vec a{}, err{};
    __device__ void put(Vec x)
    {
        Vec y = add(x, scale(err, -1)), z = add(a, y);
        err = add(add(z, scale(a, -1)), scale(y, -1));
        a = z;
    }
};
// Cubic-spline softening. w holds the potential per unit target mass.
// Its derivative is the same piecewise force used by the kick.
__device__ Vec pairForce(Vec p, Vec q, float h)
{
    Vec d = sub(q, p);
    float r2 = dot(d, d);
    if (r2 >= h * h)
    {
        float inv = rsqrtf(r2), k = q.w * inv, f = k * inv * inv;
        return {d.x * f, d.y * f, d.z * f, -k};
    }
    float u = sqrtf(r2) / h, u2 = u * u, f, pot;
    if (u < .5f)
    {
        f = 32.f / 3 + u2 * (32 * u - 38.4f);
        pot = -2.8f + u2 * (16.f / 3 + u2 * (6.4f * u - 9.6f));
    }
    else
    {
        f = 64.f / 3 - 48 * u + 38.4f * u2 - 32.f / 3 * u2 * u - 1 / (15 * u2 * u);
        pot = -3.2f + 1 / (15 * u) + u2 * (32.f / 3 + u * (-16 + u * (9.6f - 32.f / 15 * u)));
    }
    f *= q.w / (h * h * h);
    return {d.x * f, d.y * f, d.z * f, pot * q.w / h};
}
__global__ void direct(const Vec* x, Vec* acc, int n, float h)
{
    __shared__ float4 tile[B];
    int t = threadIdx.x, i = blockIdx.x * B + t;
    Vec p = i < n ? x[i] : Vec{};
    Sum sum;
    for (int base = 0; base < n; base += B)
    {
        if (base + t < n)
            tile[t] = reinterpret_cast<const float4*>(x)[base + t];
        __syncthreads();
        if (i < n)
        {
            for (int j = 0; j < min(B, n - base); ++j)
                if (i != base + j)
                {
                    float4 q = tile[j];
                    sum.put(pairForce(p, {q.x, q.y, q.z, q.w}, h));
                }
        }
        __syncthreads();
    }
    if (i < n)
        acc[i] = sum.a;
}

// A compressed octree. Each split consumes at least one of 21 octal digits.
// Each internal node has >=2 children, so 2N slots suffice even for degenerate input.
struct Node
{
    Vec com;
    float xx, yy, zz, xy, xz, yz; // trace-free quadrupole about the center of mass
    float radius;
    int lo, hi, child, count, next;
};
struct Tree
{
    int start[levels + 1], end[levels + 1], used;
    int sizeBits;
};
__global__ void bounds(const Vec* x, int n, Tree* t, Node* tree)
{
    int i = blockIdx.x * B + threadIdx.x;
    if (!i)
    {
        t->used = t->end[0] = 1;
        tree[0].lo = 0;
        tree[0].hi = n;
        tree[0].next = -1;
    }
    float r = 0;
    if (i < n)
    {
        Vec p = x[i];
        r = fmaxf(fabsf(p.x), fmaxf(fabsf(p.y), fabsf(p.z)));
    }
    for (int j = 16; j; j /= 2)
        r = fmaxf(r, __shfl_down_sync(0xffffffff, r, j));
    if (!(threadIdx.x % 32))
        atomicMax(&t->sizeBits, __float_as_int(r));
}
__device__ Key spread(Key u)
{
    u = (u | (u << 32)) & 0x1f00000000ffffULL;
    u = (u | (u << 16)) & 0x1f0000ff0000ffULL;
    u = (u | (u << 8)) & 0x100f00f00f00f00fULL;
    u = (u | (u << 4)) & 0x10c30c30c30c30c3ULL;
    return (u | (u << 2)) & 0x1249249249249249ULL;
}
__device__ Key quant(float x, float f)
{
    return spread(unsigned(fminf(2097151.f, fmaxf(0.f, x * f + 1048576.f))));
}
__global__ void makeKeys(const Vec* x, int n, Tree* t, Key* keys, int* id)
{
    int i = blockIdx.x * B + threadIdx.x;
    if (i >= n)
        return;
    float f = 1048576.f / fmaxf(__int_as_float(t->sizeBits), .0001f);
    Vec p = x[i];
    id[i] = i;
    keys[i] = quant(p.x, f) | (quant(p.y, f) << 1) | (quant(p.z, f) << 2);
}
__global__ void reorder(const Vec* x, int n, const int* index, Vec* ordered)
{
    int i = blockIdx.x * B + threadIdx.x;
    if (i < n)
        ordered[i] = x[index[i]];
}
__global__ void split(Tree* t, Node* nodes, const Key* keys, int depth)
{
    for (int i = t->start[depth] + blockIdx.x * B + threadIdx.x; i < t->end[depth]; i += gridDim.x * B)
    {
        Node& p = nodes[i];
        p.count = 0;
        auto diff = keys[p.lo] ^ keys[p.hi - 1];
        if (p.hi - p.lo <= 16 || !diff)
            continue;
        int shift = ((63 - __clzll(diff)) / 3) * 3;
        int begin[9], k = 0, lo = p.lo;
        while (lo < p.hi)
        {
            begin[k++] = lo;
            Key prefix = keys[lo] >> shift;
            int a = lo + 1, b = p.hi;
            while (a < b)
            {
                int m = (a + b) / 2;
                if ((keys[m] >> shift) <= prefix)
                    a = m + 1;
                else
                    b = m;
            }
            lo = a;
        }
        begin[k] = p.hi;
        int first = atomicAdd(&t->used, k);
        p.child = first;
        p.count = k;
        for (int j = 0; j < k; ++j)
        {
            Node& c = nodes[first + j];
            c.lo = begin[j];
            c.hi = begin[j + 1];
            c.next = j + 1 < k ? first + j + 1 : p.next;
        }
    }
}
__global__ void finishLevel(Tree* t, int depth)
{
    t->start[depth + 1] = t->end[depth];
    t->end[depth + 1] = t->used;
}
__global__ void moments(Tree* t, Node* nodes, const Vec* x, int depth)
{
    for (int i = t->start[depth] + blockIdx.x * B + threadIdx.x; i < t->end[depth]; i += gridDim.x * B)
    {
        Node& p = nodes[i];
        int k = p.count ? p.count : p.hi - p.lo;
        Vec origin = x[p.lo];
        Sum s;
        for (int j = 0; j < k; j++)
        {
            Vec b = p.count ? nodes[p.child + j].com : x[p.lo + j];
            Vec d = scale(sub(b, origin), b.w);
            d.w = b.w;
            s.put(d);
        }
        Vec center = add(origin, scale(s.a, 1 / s.a.w));
        center.w = s.a.w;
        p.com = center;
        float radius = 0;
        Sum diag, off;
        for (int j = 0; j < k; j++)
        {
            Vec b = p.count ? nodes[p.child + j].com : x[p.lo + j];
            Vec d = sub(b, center);
            float d2 = dot(d, d), mass = b.w;
            Vec a = {(3 * d.x * d.x - d2) * mass, (3 * d.y * d.y - d2) * mass, (3 * d.z * d.z - d2) * mass, 0};
            Vec e = {3 * d.x * d.y * mass, 3 * d.x * d.z * mass, 3 * d.y * d.z * mass, 0};
            float r = sqrtf(d2);
            if (p.count)
            {
                Node& c = nodes[p.child + j];
                r += c.radius;
                a = add(a, {c.xx, c.yy, c.zz, 0});
                e = add(e, {c.xy, c.xz, c.yz, 0});
            }
            radius = fmaxf(radius, r);
            diag.put(a);
            off.put(e);
        }
        p.radius = radius;
        p.xx = diag.a.x;
        p.yy = diag.a.y;
        p.zz = diag.a.z;
        p.xy = off.a.x;
        p.xz = off.a.y;
        p.yz = off.a.z;
    }
}
__device__ Vec multipole(const Node& p, Vec d, float r2)
{
    float inv = rsqrtf(r2), a = inv * inv, b = inv * a, c = b * a;
    Vec q = {p.xx * d.x + p.xy * d.y + p.xz * d.z, p.xy * d.x + p.yy * d.y + p.yz * d.z,
             p.xz * d.x + p.yz * d.y + p.zz * d.z, 0};
    float u = dot(d, q) * c;
    Vec result = add(scale(d, p.com.w * b + 2.5f * u * a), scale(q, -c));
    result.w = -p.com.w * inv - .5f * u;
    return result;
}
// Adjacent lanes follow Morton neighbours. Threaded sibling links avoid per-thread stacks.
__global__ void traverse(const Vec* x, const int* ids, Vec* acc, int n, const Node* nodes, float h, float theta,
                         int first)
{
    int i = first + blockIdx.x * B + threadIdx.x;
    if (i >= n)
        return;
    Vec target = x[i];
    Sum s;
    for (int at = 0; at != -1;)
    {
        const Node& p = nodes[at];
        Vec d = sub(p.com, target);
        float r2 = dot(d, d);
        // Size-based opening test with a conservative radius-to-width conversion.
        float limit = fmaxf(1.5f * p.radius / theta, p.radius + h);
        if (r2 > limit * limit && (i < p.lo || i >= p.hi))
            s.put(multipole(p, d, r2));
        else if (p.count)
        {
            at = p.child;
            continue;
        }
        else if (p.radius == 0 && i >= p.lo && i < p.hi)
        {
            // Coincident leaf. Remove only this target's own potential.
            Vec q = p.com;
            q.w -= target.w;
            s.put(pairForce(target, q, h));
        }
        else
        {
            for (int j = p.lo; j < p.hi; j++)
                if (i != j)
                    s.put(pairForce(target, x[j], h));
        }
        at = p.next;
    }
    acc[ids[i]] = s.a;
}

__device__ Vec haloForce(Vec d, float mass, float radius)
{
    float r = sqrtf(dot(d, d)), inv = 1 / (r + radius);
    Vec a = scale(d, mass * inv * inv / fmaxf(r, 1e-10f));
    a.w = -mass * inv;
    return a;
}
__global__ void external(const Vec* x, Vec* acc, int n, const Halo* halos, int nh)
{
    int i = blockIdx.x * B + threadIdx.x;
    if (i >= n)
        return;
    Vec a = acc[i];
    for (int j = 0; j < nh; j++)
    {
        Halo h = halos[j];
        auto f = haloForce(sub(h.pos, x[i]), h.pos.w, h.vel.w);
        f.w *= 2; // Particle-halo potential is counted on the particle side only.
        a = add(a, f);
    }
    acc[i] = a;
}
__device__ Vec warpSum(Vec v)
{
    for (int i = 16; i; i >>= 1)
    {
        v.x += __shfl_down_sync(0xffffffff, v.x, i);
        v.y += __shfl_down_sync(0xffffffff, v.y, i);
        v.z += __shfl_down_sync(0xffffffff, v.z, i);
        v.w += __shfl_down_sync(0xffffffff, v.w, i);
    }
    return v;
}
__device__ Vec blockSum(Vec a)
{
    __shared__ float4 partial[B / 32];
    Vec v = warpSum(a);
    unsigned t = threadIdx.x;
    if (!(t % 32))
        partial[t / 32] = make_float4(v.x, v.y, v.z, v.w);
    __syncthreads();
    auto w = t < B / 32 ? partial[t] : make_float4(0, 0, 0, 0);
    __syncthreads();
    return warpSum({w.x, w.y, w.z, w.w});
}
__global__ void reaction(const Vec* x, int n, const Halo* halos, Vec* tmp)
{
    int k = blockIdx.y;
    Halo h = halos[k];
    Sum sum;
    for (int i = blockIdx.x * B + threadIdx.x; i < n; i += gridDim.x * B)
        sum.put(haloForce(sub(x[i], h.pos), x[i].w, h.vel.w));
    Vec v = blockSum(sum.a);
    if (threadIdx.x == 0)
        tmp[k * B + blockIdx.x] = v;
}
__global__ void haloTotal(const Halo* halos, Vec* acc, const Vec* tmp, int nh)
{
    int k = blockIdx.x;
    Halo h = halos[k];
    Vec v = blockSum(tmp[k * B + threadIdx.x]);
    if (threadIdx.x == 0)
    {
        v.w = 0;
        for (int j = 0; j < nh; j++)
            if (j != k)
            {
                auto b = halos[j];
                v = add(v, haloForce(sub(b.pos, h.pos), b.pos.w, h.vel.w + b.vel.w));
            }
        acc[k] = v;
    }
}
__device__ void shift(Vec& x, Vec v, float dt)
{
    x.x = fmaf(dt, v.x, x.x);
    x.y = fmaf(dt, v.y, x.y);
    x.z = fmaf(dt, v.z, x.z);
}
__global__ void advance(Vec* x, Vec* v, const Vec* a, int n, Halo* halos, const Vec* ha, int nh, float dt,
                        bool drift)
{
    int i = blockIdx.x * B + threadIdx.x;
    if (i < n)
    {
        Vec u = v[i];
        shift(u, a[i], .5f * dt);
        v[i] = u;
        if (drift)
            shift(x[i], u, dt);
    }
    if (i < nh)
    {
        Halo h = halos[i];
        shift(h.vel, ha[i], .5f * dt);
        if (drift)
            shift(h.pos, h.vel, dt);
        halos[i] = h;
    }
}
__global__ void pack(const Vec* x, const Vec* v, Vec* out, int n, bool dark)
{
    int i = blockIdx.x * B + threadIdx.x;
    if (i < n)
    {
        Vec p = x[i], u = v[i];
        if (u.w < 0 && !dark)
            p.w = 0;
        out[i * 2] = p;
        out[i * 2 + 1] = u;
    }
}
struct Totals
{
    Vec energy, center, momentum, disk, velocity;
};
__global__ void reduce(const Vec* x, const Vec* v, const Vec* a, int n, const Halo* halos, const Vec* ha,
                       int nh, Totals* out, float group)
{
    Sum e, c, m, dc, dv;
    for (int i = blockIdx.x * B + threadIdx.x; i < n + nh; i += gridDim.x * B)
    {
        Vec p = i < n ? x[i] : halos[i - n].pos, u = i < n ? v[i] : halos[i - n].vel;
        float pot = i < n ? a[i].w : ha[i - n].w;
        float angular = p.w * (p.x * u.y - p.y * u.x);
        bool star = i < n && u.w == group;
        e.put({.5f * p.w * dot(u, u), .5f * p.w * pot, angular, star ? angular : 0.f});
        p.w = fabsf(p.w);
        float mass = p.w;
        p.w = u.w = 1;
        c.put(scale(p, mass));
        m.put(scale(u, mass));
        if (star)
        {
            dc.put(scale(p, mass));
            dv.put(scale(u, mass));
        }
    }
    Totals r = {blockSum(e.a), blockSum(c.a), blockSum(m.a), blockSum(dc.a), blockSum(dv.a)};
    if (threadIdx.x == 0)
        out[blockIdx.x] = r;
}
__global__ void analyzeRings(const Vec* x, const Vec* v, int n, Vec center, Vec velocity, float group, float w,
                             Vec rot, Ring* rings)
{
    int i = blockIdx.x * B + threadIdx.x;
    if (i >= n || v[i].w != group)
        return;
    Vec p = sub(x[i], center), u = sub(v[i], velocity);
    // Project into the initial plane of the chosen disk.
    Vec ex{rot.x, rot.y, 0, 0}, ey{-rot.y * rot.z, rot.x * rot.z, rot.w, 0};
    float X = dot(p, ex), Y = dot(p, ey), Z = dot(p, {rot.y * rot.w, -rot.x * rot.w, rot.z, 0});
    float r = sqrtf(X * X + Y * Y);
    int k = int(r / w);
    if (k >= bins || r == 0)
        return;
    float cx = X / r, sy = Y / r, vr = cx * dot(u, ex) + sy * dot(u, ey),
          vt = cx * dot(u, ey) - sy * dot(u, ex);
    auto& b = rings[k];
    float m = x[i].w;
    atomicAdd(&b.count, 1.f);
    atomicAdd(&b.mass, m);
    atomicAdd(&b.vr, m * vr);
    atomicAdd(&b.vr2, m * vr * vr);
    atomicAdd(&b.z2, m * Z * Z);
    atomicAdd(&b.vt, m * vt);
    float c = cx, s = sy;
    for (int j = 0; j < 6; j++)
    {
        atomicAdd(b.cosM + j, m * c);
        atomicAdd(b.sinM + j, m * s);
        float next = c * cx - s * sy;
        s = c * sy + s * cx;
        c = next;
    }
}
} // anonymous namespace

struct Gpu::Impl
{
    Scene scene;
    int n, nh, blocks;
    std::uint64_t tick;
    Solver method;
    Array<Vec> x, v, a, ha, tmp, ordered;
    Array<Halo> halos;
    Array<Key> keys, sorted;
    Array<int> ids, index;
    Array<Tree> tree;
    Array<Node> nodes;
    Array<char> scratch;
    Array<Totals> totals;
    Array<Ring> rings;
    size_t bytes{};
    Stream stream;
    Event start, build, gravity, finish;
    cudaGraphicsResource_t gl[2]{};

    Impl(const State& s)
        : scene(s.scene), n(int(s.pos.size())), nh(int(s.halos.size())), blocks((n + B - 1) / B), tick(s.tick),
          method(scene.solver)
    {
        validate(s);
        if (method == Solver::Auto)
            method = n <= 32768 ? Solver::Direct : Solver::Tree;
        x.upload(s.pos);
        v.upload(s.vel);
        halos.upload(s.halos);
        a.alloc(n);
        ha.alloc(nh);
        tmp.alloc(B * nh);
        totals.alloc(256);
        rings.alloc(bins);
        if (method == Solver::Tree)
        {
            keys.alloc(n);
            sorted.alloc(n);
            ids.alloc(n);
            index.alloc(n);
            tree.alloc(1);
            nodes.alloc(size_t(n) * 2);
            ordered.alloc(n);
            ck(cub::DeviceRadixSort::SortPairs(nullptr, bytes, keys.data, sorted.data, ids.data, index.data, n,
                                               0, 63, stream.s));
            scratch.alloc(bytes);
        }
        start.mark(stream.s);
        force();
        finish.mark(stream.s);
        ck(cudaStreamSynchronize(stream.s));
    }
    ~Impl()
    {
        cudaStreamSynchronize(stream.s);
        for (auto resource : gl)
            if (resource)
                cudaGraphicsUnregisterResource(resource);
    }
    void force()
    {
        auto st = stream.s;
        float h = scene.epsilon * 2.8f;
        if (method == Solver::Direct)
        {
            build.mark(st);
            direct<<<blocks, B, 0, st>>>(x.data, a.data, n, h);
        }
        else
        {
            ck(cudaMemsetAsync(tree.data, 0, sizeof(Tree), st));
            bounds<<<blocks, B, 0, st>>>(x.data, n, tree.data, nodes.data);
            makeKeys<<<blocks, B, 0, st>>>(x.data, n, tree.data, keys.data, ids.data);
            ck(cub::DeviceRadixSort::SortPairs(scratch.data, bytes, keys.data, sorted.data, ids.data,
                                               index.data, n, 0, 63, st));
            reorder<<<blocks, B, 0, st>>>(x.data, n, index.data, ordered.data);
            int grid = std::min(1024, blocks);
            for (int l = 0; l < levels; l++)
            {
                split<<<grid, B, 0, st>>>(tree.data, nodes.data, sorted.data, l);
                finishLevel<<<1, 1, 0, st>>>(tree.data, l);
            }
            for (int l = levels - 1; l >= 0; l--)
                moments<<<grid, B, 0, st>>>(tree.data, nodes.data, ordered.data, l);
            build.mark(st);
            // Bound individual launches to keep the display GPU schedulable under WDDM.
            constexpr int batch = 2048;
            for (int first = 0; first < blocks; first += batch)
                traverse<<<std::min(batch, blocks - first), B, 0, st>>>(ordered.data, index.data, a.data, n,
                                                                        nodes.data, h, scene.theta, first * B);
        }
        if (nh)
        {
            external<<<blocks, B, 0, st>>>(x.data, a.data, n, halos.data, nh);
            reaction<<<dim3(B, nh), B, 0, st>>>(x.data, n, halos.data, tmp.data);
            haloTotal<<<nh, B, 0, st>>>(halos.data, ha.data, tmp.data, nh);
        }
        gravity.mark(st);
        ck(cudaGetLastError());
    }
    void integrate(bool drift)
    {
        advance<<<blocks, B, 0, stream.s>>>(x.data, v.data, a.data, n, halos.data, ha.data, nh, scene.dt / myr,
                                            drift);
        ck(cudaGetLastError());
    }
};
Gpu::Gpu(const State& state) : p(std::make_unique<Impl>(state))
{
}
Gpu::~Gpu() = default;
void Gpu::step()
{
    p->start.mark(p->stream.s);
    p->integrate(true);
    p->force();
    p->integrate(false);
    p->finish.mark(p->stream.s);
    p->tick++;
}
bool Gpu::ready() const
{
    auto r = cudaStreamQuery(p->stream.s);
    if (r == cudaErrorNotReady)
        return false;
    ck(r);
    return true;
}
void Gpu::wait() const
{
    ck(cudaStreamSynchronize(p->stream.s));
}
std::uint64_t Gpu::tick() const
{
    return p->tick;
}
Solver Gpu::solver() const
{
    return p->method;
}
std::size_t Gpu::freeBytes()
{
    size_t f, t;
    ck(cudaMemGetInfo(&f, &t));
    return f;
}
Timings Gpu::timings() const
{
    wait();
    Timings t;
    ck(cudaEventElapsedTime(&t.build, p->start.e, p->build.e));
    ck(cudaEventElapsedTime(&t.gravity, p->build.e, p->gravity.e));
    ck(cudaEventElapsedTime(&t.step, p->start.e, p->finish.e));
    return t;
}
State Gpu::snapshot() const
{
    wait();
    return {p->scene, p->tick, p->x.download(p->n), p->v.download(p->n), p->halos.download(p->nh)};
}
std::vector<Vec> Gpu::accelerations() const
{
    wait();
    return p->a.download(p->n);
}
Stats Gpu::analyze(int disk) const
{
    auto& component = p->scene.groups.at(disk);
    reduce<<<256, B, 0, p->stream.s>>>(p->x.data, p->v.data, p->a.data, p->n, p->halos.data, p->ha.data, p->nh,
                                       p->totals.data, float(disk + 1));
    wait();
    auto sums = p->totals.download(256);
    auto total = [](Vec& x, Vec y) {
        x.x += y.x;
        x.y += y.y;
        x.z += y.z;
        x.w += y.w;
    };
    for (int step = 128; step; step /= 2)
        for (int i = 0; i < step; i++)
        {
            auto& x = sums[i];
            auto& y = sums[i + step];
            total(x.energy, y.energy);
            total(x.center, y.center);
            total(x.momentum, y.momentum);
            total(x.disk, y.disk);
            total(x.velocity, y.velocity);
        }
    auto t = sums[0];
    Stats s;
    s.kinetic = t.energy.x;
    s.energy = s.kinetic + t.energy.y;
    s.lz = t.energy.z;
    s.diskLz = t.energy.w;
    s.momentum = t.momentum;
    auto mean = [](Vec x) { return Vec{x.x / x.w, x.y / x.w, x.z / x.w, 0}; };
    s.center = mean(t.center);
    s.center.w = t.center.w;
    if (t.disk.w > 0)
    {
        auto st = p->stream.s;
        ck(cudaMemsetAsync(p->rings.data, 0, bins * sizeof(Ring), st));
        float az = component.azimuth * .01745329252f, tilt = component.tilt * .01745329252f;
        analyzeRings<<<p->blocks, B, 0, st>>>(p->x.data, p->v.data, p->n, mean(t.disk), mean(t.velocity),
                                              float(disk + 1), 6 * component.radius / bins,
                                              {cosf(az), sinf(az), cosf(tilt), sinf(tilt)}, p->rings.data);
        ck(cudaMemcpyAsync(s.ring, p->rings.data, sizeof(s.ring), cudaMemcpyDeviceToHost, st));
        wait();
    }
    return s;
}
void selectGlDevice()
{
    int id;
    unsigned count = 0;
    ck(cudaGLGetDevices(&count, &id, 1, cudaGLDeviceListAll));
    if (!count)
        throw std::runtime_error("OpenGL must run on an NVIDIA CUDA device");
    ck(cudaSetDevice(id));
}
void Gpu::attach(unsigned buffer, int slot)
{
    ck(cudaGraphicsGLRegisterBuffer(&p->gl[slot], buffer, cudaGraphicsRegisterFlagsWriteDiscard));
}
void Gpu::render(int slot, bool dark) const
{
    auto st = p->stream.s;
    auto& r = p->gl[slot];
    ck(cudaGraphicsMapResources(1, &r, st));
    void* data;
    size_t size;
    auto result = cudaGraphicsResourceGetMappedPointer(&data, &size, r);
    if (result == cudaSuccess && size >= 2 * p->n * sizeof(Vec))
    {
        pack<<<p->blocks, B, 0, st>>>(p->x.data, p->v.data, static_cast<Vec*>(data), p->n, dark);
        result = cudaGetLastError();
    }
    else if (result == cudaSuccess)
        result = cudaErrorInvalidValue;
    ck(cudaGraphicsUnmapResources(1, &r, st));
    ck(result);
}
} // namespace spiralwake
