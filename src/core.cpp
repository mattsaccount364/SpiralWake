#include "spiralwake.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <format>
#include <numbers>
#include <random>
#include <stdexcept>

namespace spiralwake
{
using json = nlohmann::json;
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Component, kind, count, dark, mass, radius, height, spin, q, haloMass,
                                   haloScale, tilt, azimuth, dispersion, position, velocity)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Scene, name, groups, planar, live, seed, dt, epsilon, theta, solver)

Scene preset(int index, bool live)
{
    Scene s;
    s.name = presets[index];
    s.live = live && index < 5;
    auto& a = s.groups.front();
    if (s.live)
    {
        a.count = 1'000'000;
        a.dark = 4'000'000;
    }
    if (index == 1 || index == 2)
    {
        Component dwarf;
        dwarf.kind = Kind::Dwarf;
        dwarf.haloMass = 4.1f;
        dwarf.haloScale = 4;
        dwarf.dark = live ? 164000 : 0;
        dwarf.position = {60, 0, 0};
        dwarf.velocity = {-235, index == 1 ? 115.f : -115.f, 0};
        s.groups.push_back(dwarf);
    }
    else if (index == 3)
    {
        a.q = 1.08f;
        a.height = .21f;
        a.haloScale = 36;
    }
    else if (index == 4)
    {
        a.position = {-40, 0, 0};
        a.velocity = {115, -55, 0};
        if (!live)
            a.count = 100000;
        auto b = a;
        b.position = {40, 0, 0};
        b.velocity = {-115, 55, 0};
        b.tilt = 42;
        s.groups.push_back(b);
    }
    else if (index == 5)
    {
        s.planar = true;
        s.groups.clear();
        // Centers, population ratios and spin directions from the original settings.ini.
        auto add = [&](int n, float x, float y, float vx, float vy, float spin, float r) {
            Component c;
            c.kind = Kind::Cluster;
            c.count = n;
            c.mass = n * .0001f;
            c.position = {(x - 500) * .04f, (y - 450) * .04f, 0};
            c.velocity = {vx * 25, vy * 25, 0};
            c.spin = spin;
            c.radius = r * .04f;
            c.dispersion = 10;
            s.groups.push_back(c);
        };
        add(1500, 200, 200, -1.6f, -.6f, 1, 120);
        add(500, 500, 200, 0, 1.5f, -1.5f, 70);
        add(2000, 800, 800, .5f, 1.5f, 0, 50);
        add(1000, 800, 300, 1, -1.5f, 1, 100);
    }
    else if (index == 6)
    {
        a.kind = Kind::Cluster;
        a.spin = 0;
        a.radius = 10;
        a.dispersion = 3;
        s.dt = .05f;
    }
    return s;
}

static void check(bool ok, const char* message)
{
    if (!ok)
        throw std::runtime_error(message);
}
int validate(const Scene& s)
{
    check(s.groups.size() > 0 && s.groups.size() <= maxGroups, "Use 1 to 16 components");
    check(s.dt > 0 && s.dt <= 10 && s.epsilon >= .0001f && s.epsilon <= 10 && s.theta >= .05f && s.theta <= 1 &&
              s.seed && unsigned(s.solver) <= 2,
          "Invalid simulation settings");
    std::int64_t count = 0;
    for (auto& c : s.groups)
    {
        check(unsigned(c.kind) <= 2 && c.count > 0 && c.dark >= 0 && c.mass > 0 && c.mass <= 10000 &&
                  c.radius > .001f && c.radius <= 1000 && c.height > 0 && c.height <= 100 && c.haloMass > 0 &&
                  c.haloMass <= 10000 && c.haloScale > .001f && c.haloScale <= 10000 && c.q >= .5f &&
                  c.q <= 5 && std::abs(c.spin) <= 10 && c.dispersion >= 0 && c.dispersion < 1e5f &&
                  std::isfinite(c.tilt) && std::isfinite(c.azimuth),
              "Invalid component settings");
        for (float x : c.position)
            check(std::abs(x) < 1e6f, "Invalid position");
        for (float x : c.velocity)
            check(std::abs(x) < 1e6f, "Invalid velocity");
        check(!s.planar || c.kind == Kind::Cluster, "Use star clusters in the planar sandbox");
        if (c.kind != Kind::Dwarf)
            count += c.count;
        if (s.live && c.kind != Kind::Cluster)
        {
            check(c.dark > 0, "Live halos need particles");
            count += c.dark;
        }
    }
    check(count > 0 && count <= maxParticles, "Use between 1 and 32,000,000 bodies");
    check(s.solver != Solver::Direct || count <= 65536,
          "Direct gravity limited to 65,536 bodies. Select Auto or Tree.");
    return int(count);
}
static bool finite(Vec x)
{
    return std::isfinite(x.x) && std::isfinite(x.y) && std::isfinite(x.z) && std::isfinite(x.w);
}
void validate(const State& s)
{
    check(s.pos.size() == size_t(validate(s.scene)) && s.vel.size() == s.pos.size(),
          "Incomplete particle data");
    size_t expected = 0;
    for (auto& c : s.scene.groups)
        expected += !s.scene.live && c.kind != Kind::Cluster;
    check(s.halos.size() == expected, "Incorrect number of smooth halos");
    for (auto h : s.halos)
        check(finite(h.pos) && finite(h.vel) && h.pos.w > 0 && h.vel.w > 0, "Invalid halo");
    for (size_t i = 0; i < s.pos.size(); ++i)
    {
        float tag = std::abs(s.vel[i].w);
        check(finite(s.pos[i]) && s.pos[i].w > 0 && finite(s.vel[i]) && tag >= 1 &&
                  tag <= s.scene.groups.size() && tag == std::floor(tag),
              "Invalid particle data");
    }
}
static json encode(const Scene& scene)
{
    return {{"version", 1}, {"scene", scene}};
}
static Scene decode(const json& data)
{
    check(data.at("version") == 1, "Unsupported scene version");
    auto s = data.at("scene").get<Scene>();
    validate(s);
    return s;
}
void saveScene(const Scene& s, const fs::path& path)
{
    validate(s);
    std::ofstream out(path);
    out.exceptions(std::ios::failbit | std::ios::badbit);
    out << encode(s).dump(2) << '\n';
    out.close();
}
Scene readScene(const fs::path& path)
{
    std::ifstream in(path);
    return decode(json::parse(in));
}
struct Header
{
    // Keep the v1 signature shared by .swk, earlier .stars checkpoints and cached models.
    char magic[8] = "STARS01";
    std::uint64_t tick{};
    std::uint32_t size{}, haloCount{};
};
void saveState(const State& s, const fs::path& path)
{
    validate(s);
    auto metadata = encode(s.scene).dump();
    Header h;
    h.tick = s.tick;
    h.size = unsigned(metadata.size());
    h.haloCount = unsigned(s.halos.size());
    auto temp = path;
    temp += ".partial";
    std::ofstream out(temp, std::ios::binary);
    out.exceptions(std::ios::failbit | std::ios::badbit);
    out.write(reinterpret_cast<const char*>(&h), sizeof h);
    out.write(metadata.data(), h.size);
    auto write = [&](auto& v) {
        if (!v.empty())
            out.write(reinterpret_cast<const char*>(v.data()), v.size() * sizeof(v[0]));
    };
    write(s.halos);
    write(s.pos);
    write(s.vel);
    out.close();
    fs::rename(temp, path);
}
State readState(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary);
    in.exceptions(std::ios::failbit | std::ios::badbit);
    Header h;
    in.read(reinterpret_cast<char*>(&h), sizeof h);
    check(std::memcmp(h.magic, Header{}.magic, 8) == 0 && h.size < 1048576 && h.haloCount <= maxGroups,
          "Invalid SpiralWake checkpoint");
    std::string metadata(h.size, 0);
    in.read(metadata.data(), h.size);
    State s;
    s.scene = decode(json::parse(metadata));
    s.tick = h.tick;
    int n = validate(s.scene);
    check(fs::file_size(path) == sizeof h + h.size + h.haloCount * sizeof(Halo) + 2 * n * sizeof(Vec),
          "Checkpoint size mismatch");
    s.halos.resize(h.haloCount);
    s.pos.resize(n);
    s.vel.resize(n);
    auto read = [&](auto& v) {
        if (!v.empty())
            in.read(reinterpret_cast<char*>(v.data()), v.size() * sizeof(v[0]));
    };
    read(s.halos);
    read(s.pos);
    read(s.vel);
    validate(s);
    return s;
}

State sampleCluster(const Component& c, unsigned seed, bool planar)
{
    State s;
    s.scene.groups = {c};
    s.scene.planar = planar;
    s.reserve(c.count);
    std::mt19937 gen(seed);
    std::uniform_real_distribution<float> u;
    std::normal_distribution<float> g(0, 1);
    for (int i = 0; i < c.count; i++)
    {
        float phi = 2 * std::numbers::pi_v<float> * u(gen);
        float z = planar ? 0.f : 2 * u(gen) - 1;
        float r = c.radius * (planar ? std::sqrt(u(gen)) : std::cbrt(u(gen)));
        float R = r * std::sqrt(1 - z * z), x = std::cos(phi), y = std::sin(phi);
        float v = c.spin * std::sqrt(c.mass / c.radius) * (R / c.radius), d = c.dispersion / kms;
        s.pos.push_back({R * x, R * y, r * z, c.mass / c.count});
        s.vel.push_back({-v * y + d * g(gen), v * x + d * g(gen), planar ? 0 : d * g(gen), 1});
    }
    return s;
}
void append(State& s, const State& model, int index)
{
    auto& c = s.scene.groups[index];
    auto transform = [&](Vec v, bool speed) {
        float a = c.tilt * std::numbers::pi_v<float> / 180, b = c.azimuth * std::numbers::pi_v<float> / 180;
        auto& center = speed ? c.velocity : c.position;
        float k = speed ? 1 / kms : 1;
        if (s.scene.planar)
            a = 0;
        float y = v.y * std::cos(a) - v.z * std::sin(a);
        return Vec{v.x * std::cos(b) - y * std::sin(b) + center[0] * k,
                   v.x * std::sin(b) + y * std::cos(b) + center[1] * k,
                   s.scene.planar ? 0 : v.y * std::sin(a) + v.z * std::cos(a) + center[2] * k, v.w};
    };
    for (size_t i = 0; i < model.pos.size(); i++)
    {
        auto v = model.vel[i];
        v.w = std::copysign(float(index + 1), v.w);
        if (c.kind == Kind::Disk && v.w > 0 && c.spin < 0)
        {
            v.x = -v.x;
            v.y = -v.y;
            v.z = -v.z;
        }
        s.pos.push_back(transform(model.pos[i], false));
        s.vel.push_back(transform(v, true));
    }
    for (auto& h : model.halos)
        s.halos.push_back({transform(h.pos, false), transform(h.vel, true)});
}
std::string modelKey(const Component& c, bool live, unsigned seed)
{
    auto m = c;
    m.position = {};
    m.velocity = {};
    m.azimuth = m.tilt = 0;
    m.spin = 1;
    if (!live)
        m.dark = 0;
    std::uint64_t hash = 14695981039346656037ULL;
    for (unsigned char ch : json(m).dump())
        hash = (hash ^ ch) * 1099511628211ULL;
    return std::format("agama1-{}-{}-{:016x}.model", int(live), seed, hash);
}
State generate(const Scene& scene, const fs::path& cache)
{
    State s;
    s.scene = scene;
    s.reserve(validate(scene));
    for (int i = 0; i < int(scene.groups.size()); i++)
    {
        auto& c = scene.groups[i];
        unsigned seed = scene.seed + unsigned(i) * 7919u;
        if (!seed)
            seed = 1;
        if (c.kind == Kind::Cluster)
            append(s, sampleCluster(c, seed, scene.planar), i);
        else if (c.kind == Kind::Dwarf && !scene.live)
        {
            State model;
            model.halos.push_back({{0, 0, 0, c.haloMass}, {0, 0, 0, c.haloScale}});
            append(s, model, i);
        }
        else
            append(s, readState(cache / modelKey(c, scene.live, seed)), i);
    }
    validate(s);
    return s;
}
} // namespace spiralwake
