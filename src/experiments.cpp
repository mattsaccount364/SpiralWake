#include "lab.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <chrono>
#include <format>
#include <fstream>
#include <thread>
#include <future>
#include <stdexcept>
#include <iostream>
#include <sstream>
namespace spiralwake
{
using json = nlohmann::json;
namespace
{
using Clock = std::chrono::steady_clock;
struct Job
{
    Scene scene;
    json params;
    int steps{}, measure{}, record{}, checkpoint{}, conservation{}, tracks{}, samples{}, full{};
    uint64_t estimate{};
};
struct Plan
{
    Schedule schedule;
    std::vector<Job> jobs;
    uint64_t budget{};
};
int ticks(float t, float step)
{
    auto v = t / step;
    if (!(v >= 1 && v < 1.e8f && std::abs(v - std::round(v)) < .005f))
        throw std::invalid_argument("Intervals must be positive multiples of dt");
    return int(std::round(v));
}
void expand(const json& options, const json& grid, json vars, Plan& p)
{
    for (auto& [name, values] : grid.items())
        if (!vars.contains(name))
        {
            if (!values.is_array() || values.empty())
                throw std::invalid_argument("Sweep dimensions need values");
            for (auto& v : values)
            {
                vars[name] = v;
                expand(options, grid, vars, p);
            }
            return;
        }
    if (p.jobs.size() >= 10000)
        throw std::invalid_argument("Campaign larger than 10000 cases");
    Job job;
    auto& s = job.scene;
    if (options.contains("scene"))
    {
        s = parseScene(options.at("scene").dump());
        if (vars.contains("live"))
            s.live = vars["live"].get<bool>();
    }
    else
        s = preset(vars.value("preset", options.value("preset", 1)),
                   vars.value("live", options.value("live", false)));
    if (vars.contains("resolution"))
        setProfile(s, vars["resolution"].get<int>());
    auto& c = s.groups.front();
    for (auto& [k, v] : vars.items())
    {
        if (k == "seed")
            s.seed = v;
        else if (k == "q")
            c.q = v;
        else if (k == "count")
            c.count = v;
        else if (k == "dark")
            c.dark = v;
        else if (k == "haloScale")
            c.haloScale = v;
        else if (k == "profile")
            c.profile = Profile(v.get<int>());
        else if (k == "dt")
            s.dt = v;
        else if (k == "epsilon")
            s.epsilon = v;
        else if (k == "theta")
            s.theta = v;
        else if (k == "perturb")
            s.perturb = v;
        else if (k == "ratio" || k == "inclination" || k == "pericenter" || k == "crossingSpeed" ||
                 k == "excess")
        {
            if (s.groups.size() < 2)
                throw std::invalid_argument("Companion required");
        }
        else if (k != "live" && k != "preset" && k != "resolution")
            throw std::invalid_argument("Unknown sweep dimension " + k);
    }
    if (s.groups.size() > 1)
    {
        auto& d = s.groups[1];
        if (vars.contains("ratio"))
        {
            d.haloMass = c.haloMass * vars["ratio"].get<float>();
            if (responsive(d, s.live))
                d.dark = std::max(1000, int(c.dark * d.haloMass / c.haloMass));
        }
        if (vars.contains("inclination") || vars.contains("pericenter") || vars.contains("excess"))
            encounter(d, c, 60, vars.value("pericenter", 12.f), vars.value("excess", 120.f),
                      vars.value("inclination", 0.f));
        if (vars.contains("crossingSpeed"))
            d.velocity[2] = -vars["crossingSpeed"].get<float>();
    }
    if (vars.contains("profile") && c.profile != Profile::Hernquist)
    {
        // Match the uncontracted enclosed halo mass at 8 kpc to a Hernquist reference.
        constexpr float r = 8;
        float fraction = std::pow(r / (r + c.haloScale), 2.f);
        if (c.profile == Profile::Core)
            c.haloScale = r * (1 / std::cbrt(fraction) - 1);
        else
        {
            auto integral = [&](float x) {
                double sum = 0;
                for (int j = 0; j < 2048; j++)
                {
                    double u = x * (j + .5) / 2048;
                    sum += u / ((1 + u) * (1 + u)) * std::exp(-u * u / (c.concentration * c.concentration));
                }
                return sum * x / 2048;
            };
            float lo = 0, hi = 5 * c.concentration;
            auto target = fraction * integral(hi);
            for (int j = 0; j < 32; j++)
            {
                float x = (lo + hi) / 2;
                if (integral(x) < target)
                    lo = x;
                else
                    hi = x;
            }
            c.haloScale = 2 * r / (lo + hi);
        }
    }
    const auto n = validate(s);
    job.params = vars;
    if (!options.contains("scene") && !vars.contains("preset"))
        job.params["preset"] = options.value("preset", 1);
    if (options.contains("live") && !vars.contains("live"))
        job.params["live"] = s.live;
    job.steps = ticks(options.value("duration", 500.f), s.dt);
    job.measure = ticks(options.value("measure", 5.f), s.dt);
    job.conservation = ticks(options.value("conservation", 1.f), s.dt);
    job.record = ticks(options.value("record", 25.f), s.dt);
    job.checkpoint = ticks(options.value("checkpoint", 100.f), s.dt);
    if (job.checkpoint % job.measure)
        throw std::invalid_argument("Checkpoint interval must divide into whole measurements");
    job.samples = std::clamp(options.value("samples", 32768), 0, n);
    job.tracks = std::clamp(options.value("tracks", 256), 0, n);
    job.full = options.value("full", false) ? job.record : 0;
    job.estimate = (job.steps / job.measure + 2ull) * (48000 + 32ull * job.tracks + 4ull * job.tracks) +
                   (job.steps / job.record + 2ull) * (36ull * job.samples + (job.full ? 96ull * n : 0)) +
                   3ull * 96 * n + 2000000;
    p.schedule.bytes += job.estimate;
    p.schedule.maxMemory = std::max(p.schedule.maxMemory, float(Gpu::estimate(s)) / 1073741824.f);
    p.jobs.push_back(std::move(job));
}
Plan plan(const json& doc)
{
    if (doc.value("version", 0) != 1 || !doc.contains("cases"))
        throw std::invalid_argument("Expected a version 1 campaign");
    Plan p;
    float limit = doc.value("storageGiB", 32.f);
    if (!(limit > 0 && limit < 100000))
        throw std::invalid_argument("Invalid disk budget");
    p.budget = uint64_t(limit * 1073741824.f);
    for (auto& group : doc.at("cases"))
    {
        json spec = doc;
        spec.erase("cases");
        spec.update(group);
        expand(spec, spec.value("grid", json::object()), json::object(), p);
    }
    p.schedule.cases = int(p.jobs.size());
    if (!p.schedule.cases)
        throw std::invalid_argument("Empty campaign");
    return p;
}
std::string fingerprint(const State& s)
{
    uint64_t value = 14695981039346656037ull;
    auto hash = [&](auto& a) {
        for (auto b : std::as_bytes(std::span(a)))
            value = (value ^ std::to_integer<unsigned>(b)) * 1099511628211ull;
    };
    hash(s.pos);
    hash(s.vel);
    hash(s.halos);
    return std::format("{:016x}", value);
}
std::string trimTo(const fs::path& file, float limit)
{
    std::istringstream in(readText(file));
    std::string line, out;
    if (!std::getline(in, line))
        throw std::runtime_error("Missing measurement history");
    out = line + "\n";
    while (std::getline(in, line))
    {
        if (std::stof(line) > limit)
            break;
        out += line + '\n';
    }
    return out;
}
std::string row(const Survey& s, float drift, float lz, float force)
{
    std::ostringstream o;
    o << s.time;
    for (float v : {drift,           lz,          s.outer,           s.annular,  s.local,
                    s.streaming,     s.thickness, s.migration,       s.fraction, s.bar,
                    s.barRadius,     s.barSpeed,  s.corotation,      s.buckling, s.distance,
                    s.orbitalEnergy, s.retained,  s.haloShift,       s.dipole,   s.quadrupole,
                    s.diskJ,         s.haloJ,     float(s.dominant), force,      s.maxAccel})
        o << ',' << v;
    o << '\n';
    return o.str();
}
constexpr auto columns = "time_Myr,relative_dE,dLz,outer_A2,annular_kms,local_kms,streaming_kms,thickness_kpc,"
                         "mean_abs_dRg_kpc,guided_fraction,inner_A2,bar_length_kpc,bar_speed_kms_kpc,CR_kpc,"
                         "bending_kpc,separation_kpc,orbital_energy_proxy,bound_fraction_proxy,halo_offset_kpc,"
                         "halo_m1,halo_m2,disk_Lz,halo_Lz,dominant_mode,force_p99,max_acceleration\n";
uint64_t usage(const fs::path& path)
{
    uint64_t size = 0;
    for (auto& entry : fs::recursive_directory_iterator(path))
        if (entry.is_regular_file())
            size += entry.file_size();
    return size;
}
void checkSpace(const fs::path& root, uint64_t budget, uint64_t extra)
{
    if (fs::space(root).available < extra + (1ull << 30) || usage(root) + extra > budget)
        throw std::runtime_error("Storage limit reached. Increase storageGiB or free space and resume.");
}
struct Save
{
    fs::path path;
    std::string manifest;
    Survey data;
    std::vector<Track> tracks;
};
float directError(Gpu& g, const std::vector<Vec>& a)
{
    std::vector<unsigned> ids;
    for (unsigned i = 0; i < 128; ++i)
        ids.push_back(unsigned(i * a.size() / 128));
    auto ref = g.sampleForces(ids);
    std::vector<float> errors;
    for (unsigned i = 0; i < ids.size(); i++)
    {
        auto v = ref[i], u = a[ids[i]];
        errors.push_back(std::hypot(v.x - u.x, v.y - u.y, v.z - u.z) /
                         std::max(1.e-8f, std::hypot(v.x, v.y, v.z)));
    }
    std::ranges::sort(errors);
    return errors[126];
}
void runJob(const Job& j, const fs::path& dir, const RunOptions& options, uint64_t budget, int number,
            int total)
{
    if (fs::exists(dir / "complete.json"))
        return;
    fs::create_directories(dir);
    auto journal = dir / "progress.json";
    bool resume = fs::exists(journal);
    std::string table = columns,
                health = "time_Myr,relative_dE,dLz,momentum_x,momentum_y,momentum_z,com_x,com_y,com_z\n";
    json meta;
    State state;
    if (resume)
    {
        meta = json::parse(readText(journal));
        state = readState(dir / (std::to_string(meta.at("slot").get<int>()) + ".swk"));
        if (state.tick != meta.at("tick").get<uint64_t>() || describe(state.scene) != describe(j.scene))
            throw std::runtime_error("Recovery metadata mismatch");
        table = trimTo(dir / "measurements.csv", state.tick * j.scene.dt);
        health = trimTo(dir / "conservation.csv", state.tick * j.scene.dt);
    }
    else
    {
        state = prepare(j.scene);
        meta = {{"schema", 2},
                {"scene", json::parse(describe(j.scene))},
                {"parameters", j.params},
                {"gpu", Gpu::device()},
                {"units",
                 "kpc, Myr, 1e10 Msun. Raw velocity unit 207.386 km/s. Angular momentum in kpc km/s x mass."},
                {"revision", SW_REVISION},
                {"initial", fingerprint(state)},
                {"slot", 1},
                {"tick", 0}};
    }
    auto start = int(state.tick);
    if (start > j.steps)
        throw std::runtime_error("Invalid resume tick");
    Gpu g(state, true, options.budget);
    Survey prior{};
    if (resume)
    {
        prior = inspect(state, g.accelerations());
        prior.coherent = meta.value("barSamples", 0);
    }
    state = {};
    Stats first = g.analyze();
    if (!resume)
    {
        meta["energy"] = first.energy;
        meta["angular"] = first.lz;
        atomicText(dir / "manifest.json", meta.dump(2));
    }
    float energy = meta.at("energy"), angular = meta.at("angular");
    std::future<void> io;
    fs::path partial = dir / "active.h5.partial";
    if (fs::exists(partial))
        fs::remove(partial);

    for (int step = start; step <= j.steps; step++)
    {
        if (options.cancel && options.cancel())
        {
            if (io.valid())
                io.get();
            throw std::runtime_error("Paused. Resume from the most recent recovery checkpoint.");
        }
        bool end = step == j.steps, measure = (step % j.measure == 0 || end),
             checkpoint = (step % j.checkpoint == 0 || end);
        bool record = (step % j.record == 0 || end);
        if ((!resume || step != start) && (step % j.conservation == 0 || record || measure))
        {
            auto stats = g.analyze();
            float drift = (stats.energy - energy) / std::max(std::abs(energy), 1.e-12f);
            if (!std::isfinite(drift) || std::abs(drift) > .01f)
                throw std::runtime_error("Energy drift exceeds 1%. Reduce dt or tighten gravity.");
            if (step % j.conservation == 0 || end)
                health += std::format("{},{},{},{},{},{},{},{},{}\n", step * j.scene.dt, drift,
                                      stats.lz - angular, stats.momentum.x, stats.momentum.y, stats.momentum.z,
                                      stats.center.x, stats.center.y, stats.center.z);
            if (measure || record)
            {
                auto s = g.snapshot();
                if (measure)
                {
                    auto acc = g.accelerations();
                    Survey data = inspect(s, acc, step ? &prior : nullptr);
                    if (!step)
                        g.remember(s.birth);
                    table +=
                        row(data, drift, stats.lz - angular, checkpoint ? directError(g, acc) : unavailable);
                    if (io.valid())
                        io.get();
                    io = std::async(std::launch::async,
                                    [task = Save{partial, meta.dump(), data, sample(s, j.tracks)}] {
                                        archive(task.path, task.manifest, task.data, task.tracks);
                                    });
                    prior = data;
                }
                if (record)
                {
                    auto key = std::format("frame-{:09}", step);
                    if (j.samples)
                        saveReplay(dir / (key + ".swr"), {s.tick, s.tick * j.scene.dt, sample(s, j.samples)});
                    if (j.full)
                        saveState(s, dir / (key + ".swk"));
                }
                if (checkpoint)
                {
                    if (io.valid())
                        io.get();
                    int slot = 1 - meta.at("slot").get<int>();
                    saveState(s, dir / (std::to_string(slot) + ".swk"));
                    auto target = dir / std::format("science-{:09}.h5", step);
                    fs::rename(partial, target);
                    atomicText(dir / "measurements.csv", table);
                    atomicText(dir / "conservation.csv", health);
                    meta["tick"] = step;
                    meta["slot"] = slot;
                    meta["barSamples"] = prior.coherent;
                    atomicText(journal, meta.dump(2));

                    if (!end)
                        checkSpace(dir.parent_path(), budget, std::min<uint64_t>(j.estimate, 512ull << 20));
                }
            }
        }
        if (step % 20 == 0 || end)
        {
            if (options.progress)
                options.progress(dir.filename().string(), (number + float(step) / j.steps) / total);
        }
        if (!end)
        {
            auto before = Clock::now();
            g.step();
            if (options.duty < 100)
            {
                g.wait();
                std::this_thread::sleep_for((Clock::now() - before) * ((100 - options.duty) / options.duty));
            }
            else if (step % 4 == 3)
                g.wait();
        }
    }
    atomicText(dir / "complete.json", meta.dump(2));
}
} // namespace
Schedule estimateCampaign(const fs::path& file)
{
    return plan(json::parse(readText(file))).schedule;
}
void campaign(const fs::path& file, const fs::path& root, bool resume, const RunOptions& options)
{
    auto doc = json::parse(readText(file));
    auto p = plan(doc);
    GpuLease lease;
    if (!(options.duty >= 1 && options.duty <= 100 && options.budget > 0 && options.budget <= 32))
        throw std::invalid_argument("Invalid GPU duty or budget");
    if (p.schedule.bytes > p.budget)
        throw std::runtime_error("Campaign exceeds storageGiB. Reduce recordings or increase budget.");
    if (p.schedule.maxMemory > options.budget)
        throw std::runtime_error("Insufficient GPU budget");
    if (!resume && fs::exists(root) && !fs::is_empty(root))
        throw std::runtime_error("Destination is occupied. Use resume or a fresh folder.");
    fs::create_directories(root);
    // A user can raise the storage limit while paused. Keep the physics, job order and output cadence fixed.
    auto frozen = doc;
    frozen.erase("storageGiB");
    if (!resume)
    {
        atomicText(root / "campaign.json", doc.dump(2));
        atomicText(root / "definition.json", frozen.dump(2));
    }
    else if (frozen != json::parse(readText(root / "definition.json")))
        throw std::runtime_error(
            "Campaign definition changed. Restore the original settings or start a new campaign.");
    int i = 0;
    for (auto& job : p.jobs)
    {
        auto dir = root / std::format("run-{:04}", i);
        if (!fs::exists(dir / "complete.json"))
        {
            auto own = fs::exists(dir) ? usage(dir) : 0;
            checkSpace(root, p.budget, job.estimate > own ? job.estimate - own : 0);
            runJob(job, dir, options, p.budget, i, p.schedule.cases);
        }
        ++i;
    }
    report({root});
}
void runSingle(const fs::path& input, const fs::path& root, const RunOptions& options)
{
    auto scene = json::parse(readText(input));
    if (scene.contains("cases"))
    {
        campaign(input, root, false, options);
        return;
    }
    json doc = {{"version", 1}, {"cases", json::array({json{{"scene", scene}}})}};
    if (fs::exists(root) && !fs::is_empty(root))
        throw std::runtime_error("Choose an empty destination");
    fs::create_directories(root);
    atomicText(root / "campaign.json", doc.dump(2));
    atomicText(root / "definition.json", doc.dump(2));
    campaign(root / "campaign.json", root, true, options);
}
} // namespace spiralwake
