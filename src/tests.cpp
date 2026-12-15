#include "spiralwake.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iostream>
#include <numbers>
#include <stdexcept>

using namespace spiralwake;
static void require(bool condition, const char* message)
{
    if (!condition)
        throw std::runtime_error(message);
}
static float length(Vec x)
{
    return std::sqrt(x.x * x.x + x.y * x.y + x.z * x.z);
}
static float error(Vec a, Vec b)
{
    return length({a.x - b.x, a.y - b.y, a.z - b.z}) / std::max(1.e-8f, length(a));
}
static State cluster(int n, bool flat = false)
{
    Component c;
    c.kind = Kind::Cluster;
    c.radius = 5;
    c.count = n;
    c.spin = .7f;
    return sampleCluster(c, 2003, flat);
}
static void binary(Solver method)
{
    State s = cluster(2, true);
    s.pos = {{-.75f, 0, 0, 1}, {.25f, 0, 0, 3}};
    s.vel = {{0, -1.5f, 0, 1}, {0, .5f, 0, 1}};
    s.scene.dt = std::numbers::pi_v<float> * myr / 512;
    s.scene.solver = method;
    Gpu g(s);
    auto a = g.accelerations();
    require(std::abs(a[0].x - 3) < 1e-5f && std::abs(a[1].x + 1) < 1e-5f, "Unequal mass force");
    Stats before = g.analyze();
    for (int i = 0; i < 512; i++)
        g.step();
    auto after = g.analyze();
    require(error(s.pos[0], g.snapshot().pos[0]) < .001f, "Circular orbit closure");
    require(std::abs(after.energy - before.energy) < .0001f && std::abs(after.lz - before.lz) < .0001f,
            "Binary conservation");
    require(length(after.momentum) < .0001f, "Binary momentum");
    s.pos[0].x = s.pos[1].x;
    Gpu same(s);
    auto f = same.accelerations()[0];
    require(length(f) == 0 && std::isfinite(f.w), "Coincident particles");
}
static void compare(State s)
{
    for (int i = 0; i < 20; i++)
        s.pos[i] = s.pos[20]; // duplicate keys
    s.scene.solver = Solver::Direct;
    auto ref = Gpu(s).accelerations();
    s.scene.solver = Solver::Tree;
    Gpu tree(s);
    auto a = tree.accelerations();
    std::vector<float> errors;
    for (size_t i = 0; i < a.size(); i++)
    {
        float e = error(ref[i], a[i]);
        require(std::isfinite(e), "Nonfinite acceleration");
        errors.push_back(e);
        if (s.scene.planar)
            require(a[i].z == 0, "Planar acceleration");
    }
    std::ranges::sort(errors);
    float median = errors[errors.size() / 2], p99 = errors[99 * errors.size() / 100];
    std::cout << a.size() << " bodies, median " << median * 100 << "%, p99 " << p99 * 100 << "%" << std::endl;
    require(median < .001f && p99 < .01f, "Tree accuracy");
}
static void persistence()
{
    auto folder = fs::temp_directory_path() /
                  ("SpiralWakeTests-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directory(folder);
    auto scene = preset(5);
    saveScene(scene, folder / "classic.json");
    auto s = generate(readScene(folder / "classic.json"), folder);
    require(s.pos.size() == 5000, "Classic preset");
    Gpu g(s);
    g.step();
    saveState(g.snapshot(), folder / "test.swk");
    Gpu resumed(readState(folder / "test.swk"));
    g.step();
    resumed.step();
    auto x = g.snapshot(), y = resumed.snapshot();
    require(y.tick == 2 && !std::memcmp(x.pos.data(), y.pos.data(), x.pos.size() * sizeof(Vec)), "Checkpoint");
    for (auto v : y.vel)
        require(v.z == 0, "Planar integration");
    fs::resize_file(folder / "test.swk", 128);
    bool rejected = false;
    try
    {
        readState(folder / "test.swk");
    }
    catch (const std::exception&)
    {
        rejected = true;
    }
    require(rejected, "Truncated file");
    fs::remove(folder / "test.swk");
    fs::remove(folder / "classic.json");
    fs::remove(folder);
}
static void bench()
{
    std::cout << "N,solver,MiB,build_ms,force_ms,step_ms,steps_per_s\n";
    for (int n : {5000, 8192, 16384, 32768, 65536, 100000, 250000, 1000000, 3000000, 5000000, 16000000})
    {
        auto s = cluster(n);
        for (auto method : {Solver::Direct, Solver::Tree})
        {
            if (method == Solver::Direct && n > 65536)
                continue;
            s.scene.solver = method;
            auto avail = Gpu::freeBytes();
            Gpu g(s);
            auto used = avail - Gpu::freeBytes();
            g.step();
            g.wait();
            Timings t{};
            int steps = n < 1000000 ? 12 : 4;
            for (int i = 0; i < steps; i++)
            {
                g.step();
                auto u = g.timings();
                t.build += u.build;
                t.gravity += u.gravity;
                t.step += u.step;
            }
            require(std::isfinite(g.analyze().energy), "Nonfinite benchmark");
            std::cout << n << "," << (method == Solver::Tree ? "tree" : "direct") << "," << used / 1048576
                      << "," << t.build / steps << "," << t.gravity / steps << "," << t.step / steps << ","
                      << 1000 * steps / t.step << std::endl;
        }
    }
}
static float spiral(const Stats& stats)
{
    float r = 0, t = 0;
    for (int i = 11; i < 27; i++)
    {
        auto& b = stats.ring[i];
        r += std::hypot(b.cosM[1], b.sinM[1]);
        t += b.mass;
    }
    return r / t;
}
static void experiment(const fs::path& cache, int index, int steps, bool half, bool live)
{
    Scene scene = preset(index, live);
    if (half)
        scene.dt /= 2;
    Gpu g(generate(scene, cache));
    Stats initial = g.analyze();
    std::cout << "time_Myr,relative_dE,dLz,outer_A2,rms_z_kpc,sigma_R_kms\n";
    for (int i = 0; i <= steps; i++)
    {
        if (i % (half ? 200 : 100) == 0 || i == steps)
        {
            auto s = g.analyze();
            float mass = 0, z = 0, vr2 = 0;
            for (int j = 4; j < 17; j++)
            {
                auto b = s.ring[j];
                mass += b.mass;
                z += b.z2;
                if (b.mass > 0)
                    vr2 += b.vr2 - b.vr * b.vr / b.mass;
            }
            float de = (s.energy - initial.energy) / std::abs(initial.energy);
            std::cout << i * scene.dt << "," << de << "," << s.lz - initial.lz << "," << spiral(s) << ","
                      << std::sqrt(z / mass) << "," << kms * std::sqrt(vr2 / mass) << std::endl;
            require(std::isfinite(de) && std::abs(de) < .01f, "Energy drift over 1%");
        }
        if (i < steps)
            g.step();
    }
}
int main(int argc, char** argv)
try
{
    if (argc == 2 && std::string(argv[1]) == "--benchmark")
    {
        bench();
        return 0;
    }
    if (argc >= 5 && std::string(argv[1]) == "--experiment")
    {
        int presetId = std::stoi(argv[3]);
        require(presetId >= 0 && presetId <= 4, "Preset must be 0..4");
        experiment(argv[2], presetId, std::stoi(argv[4]), argc > 5 && std::string(argv[5]) == "half", argc > 6);
        return 0;
    }
    binary(Solver::Direct);
    binary(Solver::Tree);
    compare(cluster(8193));
    compare(cluster(10001, true));
    auto s = cluster(20000);
    s.scene.groups[0].kind = Kind::Disk;
    s.halos.push_back({{0, 0, 0, 100}, {0, 0, 0, 30}});
    compare(s);
    Gpu smooth(s);
    auto initial = smooth.analyze();
    for (int i = 0; i < 32; i++)
        smooth.step();
    auto final = smooth.analyze();
    require(error(initial.momentum, final.momentum) < .02f, "Smooth halo momentum");
    persistence();
    std::cout << "All tests passed, including resume and conservation." << std::endl;
    return 0;
}
catch (const std::exception& e)
{
    std::cerr << "FAIL: " << e.what() << '\n';
    return 1;
}
