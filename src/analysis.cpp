#include "lab.hpp"
#include <algorithm>
#include <numbers>
#include <stdexcept>
#include <numeric>
#include <format>
namespace spiralwake
{
namespace
{
constexpr float pi = std::numbers::pi_v<float>;
Vec minusV(Vec a, Vec b)
{
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}
float dotV(Vec a, Vec b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
Vec cross(Vec a, Vec b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
float norm(Vec a)
{
    return std::sqrt(dotV(a, a));
}
Vec unit(Vec a, Vec fallback)
{
    float d = norm(a);
    return d > 1.e-8f ? Vec{a.x / d, a.y / d, a.z / d} : fallback;
}
struct Mean
{
    double x{}, y{}, z{}, mass{};
    void add(Vec a, float m)
    {
        x += a.x * m;
        y += a.y * m;
        z += a.z * m;
        mass += m;
    }
    Vec value(Vec fallback = {}) const
    {
        return mass > 0 ? Vec{float(x / mass), float(y / mass), float(z / mass)} : fallback;
    }
};
size_t firstCount(const State& s)
{
    const auto& c = s.scene.groups.front();
    return std::min(s.pos.size(), size_t(c.kind == Kind::Point ? 1 : c.count));
}
float var(double a, double sq, double n, double weight2)
{
    return n * n > weight2 ? float(std::max(0., (sq * n - a * a) / (n * n - weight2))) : unavailable;
}
float distance(Vec a, Vec b)
{
    return norm(minusV(a, b));
}
} // namespace
Frame diskFrame(const State& s, bool inner)
{
    Frame f;
    const auto& c = s.scene.groups.front();
    const size_t n = firstCount(s);
    // The same shrinking aperture defines position and velocity.
    for (float scale : {0.f, 3.f, 2.f, 1.5f, 1.f, 1.f, 1.f, 1.f, 1.f, 1.f, 1.f})
    {
        Mean p, v;
        for (size_t i = 0; i < n; i++)
        {
            auto a = s.pos[i];
            if (s.vel[i].w != 1 || (scale > 0 && distance(a, f.center) > scale * c.radius))
                continue;
            p.add(a, a.w);
            v.add(s.vel[i], a.w);
        }
        f.center = p.value(f.center);
        f.velocity = v.value(f.velocity);
        if (!inner)
            break;
    }
    Mean spin;
    for (size_t i = 0; i < n; i++)
    {
        auto p = minusV(s.pos[i], f.center);
        if (s.vel[i].w == 1 && norm(p) < 3 * c.radius)
            spin.add(cross(p, minusV(s.vel[i], f.velocity)), s.pos[i].w);
    }
    if (c.kind == Kind::Disk)
    {
        f.z = unit(spin.value(), f.z);
        Vec axis = std::abs(f.z.y) > .95f ? Vec{0, 0, 1} : Vec{0, 1, 0};
        f.x = unit(cross(axis, f.z), f.x);
        f.y = cross(f.z, f.x);
    }
    return f;
}
Orbit project(const Frame& f, Vec a, Vec b)
{
    auto p = minusV(a, f.center), v = minusV(b, f.velocity);
    float x = dotV(p, f.x), y = dotV(p, f.y), r = std::hypot(x, y), inv = kms / std::max(1.e-10f, r);
    float u = dotV(v, f.x), w = dotV(v, f.y);
    return {r,
            std::atan2(y, x),
            dotV(p, f.z),
            inv * (x * u + y * w),
            inv * (x * w - y * u),
            kms * dotV(v, f.z),
            kms * (x * w - y * u)};
}
void Cell::add(const Orbit& o, float w)
{
    count++;
    mass += w;
    mass2 += w * w;
    vr += w * o.radial;
    vr2 += w * o.radial * o.radial;
    vt += w * o.tangent;
    vt2 += w * o.tangent * o.tangent;
    vz += w * o.vertical;
    vz2 += w * o.vertical * o.vertical;
    z += w * o.height;
    z2 += w * o.height * o.height;
}
float Cell::variance() const
{
    return var(vr, vr2, mass, mass2);
}
float residual(const Cell* cells, int count)
{
    double sum = 0, n = 0;
    for (int j = 0; j < count; j++)
        if (cells[j].count >= 2)
        {
            sum += cells[j].mass * cells[j].variance();
            n += cells[j].mass;
        }
    return n ? float(std::sqrt(sum / n)) : unavailable;
}
float Survey::guide(float angular) const
{
    float j = std::abs(angular), last = 0, x = 0, result = unavailable;
    int matches = 0;
    for (const auto& b : rings)
    {
        float next = b.speed * b.radius;
        if (!std::isfinite(next))
        {
            last = unavailable;
            continue;
        }
        if (next < last && j >= next && j < last)
            return unavailable;
        if (next > last && j >= last && j < next)
        {
            ++matches;
            result = x + (b.radius - x) * (j - last) / (next - last);
        }
        last = next;
        x = b.radius;
    }
    return matches == 1 ? result : unavailable;
}
float angleSpeed(float now, float past, float elapsed, int m)
{
    return elapsed > 0 ? std::remainder(now - past, 2 * pi / m) * 977.7922f / elapsed : unavailable;
}
Survey inspect(State& s, std::span<const Vec> a, const Survey* previous, bool inner)
{
    if (s.pos.size() != a.size() || s.vel.size() != a.size())
        throw std::invalid_argument("Incomplete force sample");
    Survey out;
    auto& c = s.scene.groups.front();
    auto& f = out.frame;
    f = diskFrame(s, inner);
    out.time = s.tick * s.scene.dt;
    out.width = 6 * c.radius / bins;
    Cell full[bins]{};
    double ar[bins]{}, re[bins][modes]{}, im[bins][modes]{}, integrated[modes]{};
    double totalJ = 0, darkJ = 0, totalM = 0;
    Mean secondary, velocity, halo;
    for (size_t i = 0; i < s.pos.size(); i++)
    {
        auto p = s.pos[i], v = s.vel[i];
        float m = p.w;
        if (std::abs(v.w) == 2)
        {
            secondary.add(p, m);
            velocity.add(v, m);
        }
        if (std::abs(v.w) != 1)
            continue;
        if (v.w < 0)
        {
            if (distance(p, f.center) < c.haloScale)
                halo.add(p, m);
            darkJ += m * kms * dotV(f.z, cross(minusV(p, f.center), minusV(v, f.velocity)));
            continue;
        }
        auto o = project(f, p, v);
        totalJ += m * o.angular;
        if (i >= firstCount(s))
            continue;
        int k = int(o.radius / out.width);
        if (k >= bins || o.radius == 0)
            continue;

        int j = std::clamp(int((o.phi + pi) * sectors / (2 * pi)), 0, sectors - 1);
        full[k].add(o, m);
        out.grid[k][j].add(o, m);
        Vec d = minusV(p, f.center);
        ar[k] -= m * (dotV(a[i], d) - dotV(a[i], f.z) * o.height) / o.radius;
        out.maxAccel = std::max(out.maxAccel, norm(a[i]));
        float cs = std::cos(o.phi), sn = std::sin(o.phi), u = cs, w = sn;
        for (int l = 0; l < modes; l++)
        {
            re[k][l] += m * u;
            im[k][l] += m * w;
            float t = u * cs - w * sn;
            w = u * sn + w * cs;
            u = t;
        }
    }
    out.diskJ = float(totalJ);
    out.haloJ = float(darkJ);
    double variance = 0, vertical = 0, localM = 0, barX = 0, barY = 0, barM = 0, weighted = 0;
    for (int k = 0; k < bins; k++)
    {
        auto& b = out.rings[k];
        auto& q = full[k];
        b.radius = (k + .5f) * out.width;
        b.mass = float(q.mass);
        b.count = float(q.count);
        b.density = b.mass / (2 * pi * b.radius * out.width);
        b.speed = b.kappa = b.q = b.sigmaR = b.sigmaT = b.sigmaZ = b.height = b.mid = unavailable;
        std::fill_n(b.phase, modes, unavailable);
        std::fill_n(b.pattern, modes, unavailable);
        std::fill_n(b.pitch, modes, unavailable);
        if (q.count < 8)
            continue;
        b.speed = ar[k] > 0 ? float(kms * std::sqrt(b.radius * ar[k] / q.mass)) : unavailable;
        b.mid = float(q.z / q.mass);
        b.height = std::sqrt(var(q.z, q.z2, q.mass, q.mass2));
        b.sigmaR = residual(out.grid[k].data(), sectors);
        b.sigmaT = std::sqrt(var(q.vt, q.vt2, q.mass, q.mass2));
        b.sigmaZ = std::sqrt(var(q.vz, q.vz2, q.mass, q.mass2));
        if (k >= 4 && k < 17)
            for (const auto& cell : out.grid[k])
                if (cell.count >= 2)
                {
                    variance += cell.mass * cell.variance();
                    vertical += cell.mass * var(cell.z, cell.z2, cell.mass, cell.mass2);
                    localM += cell.mass;
                }
        if (k >= 11 && k < 27)
            totalM += q.mass;
        if (b.radius <= 1.5f * c.radius)
        {
            barX += re[k][1];
            barY += im[k][1];
            barM += q.mass;
        }
        for (int l = 0; l < modes; l++)
        {
            float strength = float(std::hypot(re[k][l], im[k][l]) / q.mass);
            b.amplitude[l] = strength;
            if (k >= 11 && k < 27)
                integrated[l] += q.mass * strength;
            if (strength < 3 / std::sqrt(q.count))
                continue;
            b.phase[l] = float(std::atan2(im[k][l], re[k][l]) / (l + 1));
            if (previous)
                b.pattern[l] =
                    angleSpeed(b.phase[l], previous->rings[k].phase[l], out.time - previous->time, l + 1);
        }
    }
    for (int k = 1; k < bins - 1; ++k)
    {
        auto& b = out.rings[k];
        auto& left = out.rings[k - 1];
        auto& right = out.rings[k + 1];
        float omega = b.speed / b.radius;
        float k2 = 2 * omega * (omega + (right.speed - left.speed) / (2 * out.width));
        if (k2 > 0 && b.density > 0)
        {
            b.kappa = std::sqrt(k2);
            b.q = b.sigmaR * b.kappa / (3.36f * kms * kms * b.density);
        }
        for (int l = 0; l < modes; l++)
        {
            float d = std::remainder(right.phase[l] - left.phase[l], 2 * pi / (l + 1));
            if (std::isfinite(b.phase[l]) && std::isfinite(d))
                b.pitch[l] = 180 / pi * std::atan2(std::log(right.radius / left.radius), std::abs(d));
        }
    }
    out.annular = residual(full + 4, 13);
    out.local = localM ? float(std::sqrt(variance / localM)) : unavailable;
    out.thickness = localM ? float(std::sqrt(vertical / localM)) : unavailable;
    out.streaming =
        localM ? std::sqrt(std::max(0.f, out.annular * out.annular - out.local * out.local)) : unavailable;
    out.outer = totalM ? float(integrated[1] / totalM) : unavailable;
    out.dominant = totalM ? int(std::max_element(integrated, integrated + modes) - integrated) + 1 : 0;
    if (barM)
    {
        out.bar = float(std::hypot(barX, barY) / barM);
        out.barAngle = float(std::atan2(barY, barX) / 2);
        int run = 0;
        for (int k = 1; k < 16; k++)
        {
            const auto& b = out.rings[k];
            if (b.amplitude[1] > .15f && std::abs(std::remainder(b.phase[1] - out.barAngle, pi)) < .18f)
            {
                if (++run >= 3)
                    out.barRadius = b.radius;
                weighted += b.mass * std::abs(b.mid);
            }
            else if (run >= 3)
                break;
            else
                run = 0;
        }
        out.buckling = float(weighted / barM);
        if (out.barRadius > 0)
            out.coherent = 1 + (previous ? previous->coherent : 0);
        if (previous && out.coherent >= 3)
        {
            out.barSpeed = angleSpeed(out.barAngle, previous->barAngle, out.time - previous->time, 2);
            for (auto& b : out.rings)
                if (b.radius >= out.barRadius && b.speed / b.radius < out.barSpeed)
                {
                    out.corotation = b.radius;
                    break;
                }
        }
    }
    // Smooth satellites have no particle IDs. Keep orbital and internal diagnostics distinct.
    int h = 0;
    for (size_t j = 0; j < s.scene.groups.size(); ++j)
    {
        auto& group = s.scene.groups[j];
        if (galaxy(group) && !responsive(group, s.scene.live))
        {
            auto b = s.halos.at(h++);
            if (j == 1)
            {
                secondary.add(b.pos, b.pos.w);
                velocity.add(b.vel, b.pos.w);
            }
        }
    }
    if (secondary.mass)
    {
        Vec p = secondary.value(), v = velocity.value();
        out.distance = distance(p, f.center);
        float speed = distance(v, f.velocity);
        out.orbitalEnergy = (.5f * speed * speed - c.haloMass / (out.distance + c.haloScale) -
                             c.mass / std::hypot(out.distance, c.radius)) *
                            kms * kms;
        double bound = 0, all = 0;
        auto& companion = s.scene.groups[1];
        for (size_t i = 0; i < a.size(); i++)
            if (std::abs(s.vel[i].w) == 2)
            {
                auto point = s.pos[i];
                float r = distance(point, p), u = distance(s.vel[i], v);
                float escape =
                    (galaxy(companion) ? companion.haloMass / (r + companion.haloScale) : 0) +
                    (companion.kind == Kind::Dwarf ? 0 : companion.mass / std::hypot(r, companion.radius));
                all += point.w;
                if (.5f * u * u < escape)
                    bound += point.w;
            }
        if (all)
            out.retained = float(bound / all);
    }
    if (halo.mass)
    {
        out.haloCenter = halo.value();
        out.haloShift = distance(out.haloCenter, f.center);
        double x1 = 0, y1 = 0, x2 = 0, y2 = 0, weight = 0;
        for (size_t i = 0; i < a.size(); i++)
            if (s.vel[i].w == -1)
            {
                auto p = minusV(s.pos[i], out.haloCenter);
                float r = std::hypot(p.x, p.y);
                if (r < 1.e-5f || r > 3 * c.haloScale)
                    continue;
                float x = p.x / r, y = p.y / r, w = s.pos[i].w;
                weight += w;
                x1 += w * x;
                y1 += w * y;
                x2 += w * (x * x - y * y);
                y2 += 2 * w * x * y;
            }
        if (weight)
        {
            out.dipole = float(std::hypot(x1, y1) / weight);
            out.quadrupole = float(std::hypot(x2, y2) / weight);
        }
    }
    bool birth = !s.tick && s.birth.empty();
    if (birth)
        s.birth.resize(a.size());
    double moved = 0, known = 0;
    if (!s.birth.empty())
        for (size_t i = 0; i < a.size(); i++)
        {
            if (!birth && i >= firstCount(s))
                break;
            auto o = project(f, s.pos[i], s.vel[i]);
            float guiding = out.guide(o.angular);
            if (birth)
            {
                Vec velocityRelative = minusV(s.vel[i], f.velocity);
                // External potentials are doubled in the force buffer for the energy reduction.
                float pot = a[i].w;
                for (auto& b : s.halos)
                    pot += b.pos.w / (distance(s.pos[i], b.pos) + b.vel.w);
                s.birth[i] = {o.radius, o.angular, guiding,
                              kms * kms * (.5f * dotV(velocityRelative, velocityRelative) + pot)};
            }
            if (i >= firstCount(s) || s.vel[i].w != 1 || !std::isfinite(guiding) ||
                !(s.birth[i].z >= 0 && s.birth[i].z < bins * out.width))
                continue;
            float initial = s.birth[i].z, m = s.pos[i].w;
            int from = int(initial / out.width), to = int(guiding / out.width);
            if (from < 0 || to < 0 || from >= bins || to >= bins)
                continue;
            moved += m * std::abs(guiding - initial);
            known += m;
            out.transport[from][to] += m;
            for (int j = std::min(from, to); j < std::max(from, to); j++)
                out.flux[j] += from < to ? m : -m;
        }
    if (known)
        out.migration = float(moved / known);
    out.fraction = std::min(1.f, float(known / c.mass));
    return out;
}
std::string population(const Scene& s, unsigned id)
{
    for (size_t k = 0; k < s.groups.size(); k++)
    {
        auto& c = s.groups[k];
        unsigned first = c.kind == Kind::Dwarf ? 0 : c.kind == Kind::Point ? 1 : c.count;
        auto label = [&](const char* name) { return std::format("{} / {}", k + 1, name); };
        if (id < first)
            return label(c.kind == Kind::Disk    ? "Thin disk"
                         : c.kind == Kind::Point ? "Central mass"
                                                 : "Cluster");
        id -= first;
        if (c.kind == Kind::Disk)
        {
            if (id < unsigned(c.thick))
                return label("Thick disk");
            id -= c.thick;
            if (id < unsigned(c.bulge))
                return label("Bulge");
            id -= c.bulge;
            if (id < unsigned(c.envelope))
                return label("Stellar halo");
            id -= c.envelope;
            if (c.central > 0)
            {
                if (!id)
                    return label("Central mass");
                --id;
            }
        }
        if (responsive(c, s.live))
        {
            if (id < unsigned(c.dark))
                return label("Dark matter");
            id -= c.dark;
        }
    }
    return "Unknown";
}
std::vector<Track> sample(const State& s, int limit)
{
    std::vector<Track> out;
    size_t n = std::min(s.pos.size(), size_t(std::max(0, limit)));
    out.reserve(n);
    for (size_t i = 0; i < n; i++)
    {
        unsigned id = unsigned(i * s.pos.size() / n);
        out.push_back({id, s.pos[id], s.vel[id]});
    }
    return out;
}
} // namespace spiralwake
