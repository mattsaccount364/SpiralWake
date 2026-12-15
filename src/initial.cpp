// Offline CPU-only initial conditions. Keep AGAMA and its native precision out of SpiralWakeCuda.
#include "spiralwake.hpp"
#include "df_factory.h"
#include "galaxymodel_base.h"
#include "galaxymodel_selfconsistent.h"
#include "math_random.h"
#include "potential_factory.h"
#include "potential_utils.h"
#include "utils_config.h"
#include <cmath>
#include <format>
#include <iostream>
#include <numbers>

namespace spiralwake
{
using namespace galaxymodel;
using Map = utils::KeyValueMap;
State equilibrium(const Component& c, bool live, unsigned seed)
{
    const bool disk = c.kind == Kind::Disk;
    const double a = c.haloScale, R = c.radius, H = c.height;
    math::randomize(seed);
    SelfConsistentModel m;
    m.sizeRadialSph = 40;
    m.lmaxAngularSph = disk ? 6 : 0;
    m.rminSph = .001 * a;
    m.rmaxSph = 45 * a;
    m.RminCyl = .01 * R;
    m.RmaxCyl = 15 * R;
    m.sizeRadialCyl = 26;
    m.zminCyl = .02 * H;
    m.zmaxCyl = 35 * H;
    m.sizeVerticalCyl = 20;
    m.verbose = false;
    auto halo = potential::createPotential(
        Map(std::format("type=Dehnen gamma=1 mass={} scaleRadius={}", c.haloMass, a)));
    m.components.emplace_back(new ComponentStatic(halo));
    const double sigma = c.mass / (2 * std::numbers::pi * R * R);
    if (disk)
    {
        auto density = potential::createDensity(
            Map(std::format("type=Disk surfaceDensity={} scaleRadius={} scaleHeight={}", sigma, R, -H)));
        m.components.emplace_back(new ComponentStatic(density, true));
    }
    updateTotalPotential(m);
    df::PtrDistributionFunction haloDF, diskDF;
    if (live)
    {
        // Eddington inversion in the combined potential. Sample the halo with a finite
        // radial cut to avoid an arbitrarily distant tail spoiling spatial resolution.
        haloDF = df::createDistributionFunction(Map("type=QuasiSpherical"), m.totalPotential.get(), halo.get());
        m.components[0] = PtrComponent(
            new ComponentWithSpheroidalDF(haloDF, halo, m.lmaxAngularSph, 0, 36, m.rminSph, m.rmaxSph));
    }
    if (disk)
    {
        // Set the minimum of the approximate radial Toomre-Q profile using
        // epicyclic frequencies in the initial disk + halo potential.
        double minQ = 1e30;
        for (int i = 1; i <= 240; i++)
        {
            double r = R * i / 40, kappa, nu, omega;
            potential::epicycleFreqs(*m.totalPotential, r, kappa, nu, omega);
            if (kappa > 0)
                minQ = std::min(minQ, kappa * std::exp(.5 * r / R) / (3.36 * sigma));
        }
        double vr = c.q / minQ;
        auto build = [&](double surface) {
            return df::createDistributionFunction(
                Map(std::format(
                    "type=QuasiIsothermal Sigma0={} Rdisk={} Hdisk={} sigmar0={} Rsigmar={} sigmamin={}",
                    surface, R * (1 - .025 * c.q), H, vr, 2 * R, .01 * vr)),
                m.totalPotential.get());
        };
        diskDF = build(sigma * c.mass / build(sigma)->totalMass());
        m.components[1] = PtrComponent(new ComponentWithDisklikeDF(
            diskDF, potential::PtrDensity(), 0, 20, m.RminCyl, m.RmaxCyl, 16, m.zminCyl, m.zmaxCyl));
    }
    for (int i = 0; i < 5; i++)
    {
        std::cout << "Equilibrium iteration " << i + 1 << "/5" << std::endl;
        doIteration(m);
    }
    State result;
    result.scene.groups = {c};
    result.scene.seed = seed;
    result.scene.live = live;
    result.reserve(validate(result.scene));
    auto sample = [&](const df::PtrDistributionFunction& dist, int n, float mass, float tag) {
        math::PRNGState rng = seed + (tag < 0 ? 8717 : 0);
        GalaxyModel model(*m.totalPotential, *m.actionFinder, *dist);
        int left = n;
        const size_t begin = result.pos.size();
        double vx = 0, vy = 0, vz = 0;
        while (left)
        {
            int chunk = std::min(500000, left);
            int request = tag < 0 ? std::max(1024, int(chunk * 1.08f)) : chunk;
            auto points = samplePosVel(model, request, math::SM_DEFAULT, &rng);
            for (size_t i = 0; i < points.size() && left; i++)
            {
                auto& b = points.point(i);
                if (tag < 0 && b.x * b.x + b.y * b.y + b.z * b.z > 1600 * a * a)
                    continue;
                result.pos.push_back({float(b.x), float(b.y), float(b.z), mass / n});
                result.vel.push_back({float(b.vx), float(b.vy), float(b.vz), tag});
                vx += b.vx;
                vy += b.vy;
                vz += b.vz;
                --left;
            }
            std::cout << (tag < 0 ? "Halo " : "Disk ") << n - left << "/" << n << std::endl;
        }
        for (size_t i = begin; i < result.vel.size(); i++)
        {
            auto& v = result.vel[i];
            v.x -= float(vx / n);
            v.y -= float(vy / n);
            v.z -= float(vz / n);
        }
    };
    if (disk)
        sample(diskDF, c.count, c.mass, 1);
    if (live)
        sample(haloDF, c.dark, c.haloMass, -1);
    else
        result.halos.push_back({{0, 0, 0, c.haloMass}, {0, 0, 0, c.haloScale}});
    validate(result);
    return result;
}
} // namespace spiralwake
int wmain(int argc, wchar_t** argv)
try
{
    using namespace spiralwake;
    if (argc < 3)
    {
        std::cout << "SpiralWakeInitialConditions <scene.json | preset index> <cache directory> [live]\n";
        return 2;
    }
    std::wstring input = argv[1];
    Scene s = input.size() == 1 && input[0] >= L'0' && input[0] <= L'6' ? preset(input[0] - L'0', argc > 3)
                                                                        : readScene(input);
    fs::path cache = argv[2];
    fs::create_directories(cache);
    for (unsigned i = 0; i < s.groups.size(); ++i)
    {
        auto c = s.groups[i];
        if (c.kind == Kind::Cluster || (c.kind == Kind::Dwarf && !s.live))
            continue;
        unsigned seed = s.seed + i * 7919u;
        if (!seed)
            seed = 1;
        auto file = cache / modelKey(c, s.live, seed);
        if (fs::exists(file))
            continue;
        c.position = {};
        c.velocity = {};
        c.spin = 1;
        c.tilt = c.azimuth = 0;
        saveState(equilibrium(c, s.live, seed), file);
        std::cout << "Wrote " << file << std::endl;
    }
    return 0;
}
catch (const std::exception& e)
{
    std::cerr << e.what() << '\n';
    return 1;
}
