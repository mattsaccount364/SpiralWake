#include "lab.hpp"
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
static void compare(State s, Solver choice = Solver::Tree)
{
    for (int i = 0; i < 20; i++)
        s.pos[i] = s.pos[20]; // duplicate keys
    s.scene.solver = Solver::Direct;
    auto ref = Gpu(s).accelerations();
    s.scene.solver = choice;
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
    auto folder =
        fs::temp_directory_path() /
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
static void research()
{
    for (int i = 0; i < int(std::size(presets)); i++)
    {
        auto s = preset(i);
        require(validate(parseScene(describe(s))) == validate(s), "Preset round-trip");
    }
    auto two = preset(1);
    two.groups[1].haloMode = 2;
    two.groups[1].dark = 12000;
    require(validate(two) == 162000, "Mixed halo population");
    auto noMem = cluster(36);
    bool blocked = false;
    try
    {
        Gpu tooBig(noMem, false, .0001f);
    }
    catch (std::runtime_error&)
    {
        blocked = true;
    }
    require(blocked, "VRAM limit");
    Cell cells[2];
    for (int j = 0; j < 2; j++)
        for (float v : {-5.f, 0.f, 5.f})
        {
            Orbit o{};
            o.radial = 100 * j + v;
            cells[j].add(o, 1);
        }
    require(std::abs(residual(cells, 2) - 5) < 1.e-4f, "Local dispersion removes coherent flows");
    Survey model;
    for (int i = 0; i < bins; i++)
    {
        model.rings[i].radius = i + .5f;
        model.rings[i].speed = 200;
    }
    require(std::abs(model.guide(1700) - 8.5f) < 1.e-5f, "Guiding radius");
    require(std::abs(angleSpeed(.12f, .02f, 5, 2) - 19.555844f) < .001f, "Pattern velocity");
    auto disk = cluster(32000, true);
    disk.scene.groups.front().kind = Kind::Disk;
    disk.halos.push_back({{0, 0, 0, 100}, {0, 0, 0, 30}});
    std::vector<Vec> forces;
    auto build = [&](float phase, bool arms) {
        forces.clear();
        for (unsigned i = 0; i < disk.pos.size(); i++)
        {
            int k = i / 1000;
            float r = (k + .5f) * 30 / 32, phi = (i % 1000) * std::numbers::pi_v<float> / 500;
            float arm = phase + (arms ? .3f * k : 0);
            float x = std::cos(phi), y = std::sin(phi);
            disk.pos[i] = {r * x, r * y, 0, 1 + .7f * std::cos(2 * (phi - arm))};
            disk.vel[i] = {-y, x, 0, 1};
            forces.push_back({-x / r, -y / r, 0, 0});
        }
    };
    build(.2f, false);
    auto a = inspect(disk, forces, nullptr, false);
    require(std::abs(a.outer - .35f) < .001f && a.barRadius > 0, "Synthetic bar");
    disk.tick = 20;
    build(.3f, false);
    auto b = inspect(disk, forces, &a, false);
    require(std::abs(b.rings[6].pattern[1] - 19.55584f) < .01f, "Recovered pattern velocity");
    build(.2f, true);
    auto spiral = inspect(disk, forces, &b, false);
    require(spiral.barRadius == 0 && spiral.dominant == 2, "Winding spiral classified as a bar");
    auto cloud = cluster(4097);
    cloud.scene.solver = Solver::Cooperative;
    cloud.scene.darkEpsilon = .12f;
    cloud.scene.adaptiveOpening = true;
    cloud.scene.compensated = true;
    cloud.scene.graphs = true;
    cloud.scene.levels = 1;
    for (size_t i = 0; i < cloud.vel.size(); i += 2)
        cloud.vel[i].w = -1;
    Gpu gpu(cloud);
    auto ref = gpu.sampleForces({2, 64, 500, 2000});
    auto acc = gpu.accelerations();
    require(error(ref[2], acc[500]) < .01f, "Symmetric softened force");
    auto start = gpu.trace({2, 64, 500, 2000});
    require(start[2].x == cloud.pos[500].x && start[3].w == cloud.pos[2000].w, "Stable identity");
    gpu.step();
    gpu.wait();
    auto saved = gpu.snapshot();
    Gpu other(saved);
    gpu.step();
    other.step();
    auto x = gpu.snapshot(), y = other.snapshot();
    require(!std::memcmp(x.pos.data(), y.pos.data(), x.pos.size() * sizeof(Vec)), "Compensated graph restart");
    auto path = gpu.trace({2, 64, 500, 2000});
    require(path.size() == 8 && path[2].x == saved.pos[500].x && path[6].x == x.pos[500].x,
            "Multi-step tracks");
    require(gpu.trace({500}).size() == 1 && gpu.trace({}).empty(), "Reset tracking");
    auto dir =
        fs::temp_directory_path() /
        ("SpiralWakeTracks-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    require(fs::create_directory(dir), "Unique testing directory");
    saveReplay(dir / "test.swr", {x.tick, 1, sample(x, 100)});
    auto replay = readReplay(dir / "test.swr");
    require(replay.tracks.size() == 100 && replay.tracks[21].id == 21 * x.pos.size() / 100, "Replay IDs");
    fs::remove(dir / "test.swr");
    auto test = dir / "plan.json", interrupted = dir / "paused", reference = dir / "reference";
    atomicText(
        test,
        R"({"version":1,"duration":4,"measure":1,"conservation":1,"checkpoint":2,"record":1,"samples":100,"cases":[{"preset":6,"grid":{"count":[160],"dt":[0.1]}}]})");
    RunOptions settings;
    settings.duty = 100;
    bool pause = false;
    settings.cancel = [&] { return pause; };
    settings.progress = [&](std::string, float p) {
        if (p >= .5f)
            pause = true;
    };
    bool interruptedOk = false;
    try
    {
        campaign(test, interrupted, false, settings);
    }
    catch (const std::runtime_error& e)
    {
        interruptedOk = std::string(e.what()).starts_with("Paused");
    }
    require(interruptedOk, "Campaign pause");
    settings.cancel = {};
    settings.progress = {};
    auto local = interrupted / "campaign.json";
    auto edited = readText(test);
    edited.replace(edited.find("160"), 3, "180");
    atomicText(local, edited);
    bool changed = false;
    try
    {
        campaign(local, interrupted, true, settings);
    }
    catch (const std::runtime_error& e)
    {
        changed = std::string(e.what()).starts_with("Campaign definition changed");
    }
    require(changed, "Edited campaign resumed");
    atomicText(local, readText(test));
    campaign(local, interrupted, true, settings);
    campaign(test, reference, false, settings);
    auto folder = interrupted / "run-0000";
    require(fs::exists(folder / "science-000000040.h5") && fs::exists(interrupted / "report.html"),
            "Missing archive or report");
    auto x1 = readState(folder / "0.swk"), x2 = readState(reference / "run-0000" / "0.swk");
    require(x1.tick == 40 && x2.tick == 40 &&
                !std::memcmp(x1.pos.data(), x2.pos.data(), x1.pos.size() * sizeof(Vec)),
            "Queue restart");
    require(readText(folder / "measurements.csv") == readText(reference / "run-0000" / "measurements.csv"),
            "Resumed measurement continuity");
    fs::remove_all(dir);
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
    compare(cluster(8193), Solver::Cooperative);
    research();
    std::cout << "All tests passed, including resume and conservation." << std::endl;
    return 0;
}
catch (const std::exception& e)
{
    std::cerr << "FAIL: " << e.what() << '\n';
    return 1;
}
