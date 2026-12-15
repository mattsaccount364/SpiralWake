#pragma once
#include "spiralwake.hpp"
#include <cmath>
#include <limits>
#include <span>
#include <functional>
namespace spiralwake
{
constexpr int modes = 12, sectors = 24;
constexpr float unavailable = std::numeric_limits<float>::quiet_NaN();
struct Frame
{
    Vec center{}, velocity{}, x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1};
};
struct Orbit
{
    float radius, phi, height, radial, tangent, vertical, angular;
};
struct Annulus
{
    float radius{}, mass{}, density{}, speed{}, kappa{}, q{}, sigmaR{}, sigmaT{}, sigmaZ{}, mid{}, height{},
        count{};
    float amplitude[modes]{}, phase[modes]{}, pattern[modes]{}, pitch[modes]{};
};
struct Cell
{
    double count{}, mass{}, vr{}, vr2{}, vt{}, vt2{}, vz{}, vz2{}, z{}, z2{}, mass2{};
    void add(const Orbit&, float);
    float variance() const;
};
struct Survey
{
    float time{}, width{}, outer{}, local{}, annular{}, streaming{}, thickness{},
        migration = unavailable, bar{}, barAngle = unavailable, barRadius{}, barSpeed = unavailable,
        corotation = unavailable, buckling{}, distance = unavailable, orbitalEnergy = unavailable,
        retained = unavailable;
    float haloShift = unavailable, dipole = unavailable, quadrupole = unavailable, diskJ{}, haloJ{}, fraction{},
          maxAccel{};
    int coherent{}, dominant{};
    Frame frame{};
    Vec haloCenter{};
    Annulus rings[bins]{};
    float transport[bins][bins]{}, flux[bins]{};
    // Surveys are passed to the asynchronous recorder and may coexist during a restart.
    // Keep the large velocity grid away from the caller's stack.
    using SectorRow = std::array<Cell, sectors>;
    std::vector<SectorRow> grid = std::vector<SectorRow>(bins);
    float guide(float angular) const;
};
Frame diskFrame(const State&, bool inner = true);
Orbit project(const Frame&, Vec position, Vec velocity);
Survey inspect(State&, std::span<const Vec> acceleration, const Survey* previous = nullptr, bool inner = true);
float residual(const Cell* cells, int count);
float angleSpeed(float now, float past, float elapsed, int harmonic);
std::string population(const Scene&, unsigned id);
struct Track
{
    Vec p, v;
    unsigned id;
    unsigned reserved[3]{};
    Track() = default;
    Track(unsigned i, Vec x, Vec u) : p(x), v(u), id(i) {}
};
std::vector<Track> sample(const State&, int limit);
struct Recording
{
    std::uint64_t tick{};
    float time{};
    std::vector<Track> tracks;
};
void saveReplay(const fs::path&, const Recording&);
Recording readReplay(const fs::path&);
void archive(const fs::path&, const std::string& manifest, const Survey&, std::span<const Track> tracks);
void atomicText(const fs::path&, const std::string&);
std::string readText(const fs::path&);
struct RunOptions
{
    float duty = 50, budget = 24;
    std::function<bool()> cancel;
    std::function<void(std::string, float)> progress;
};
struct Schedule
{
    int cases{};
    std::uint64_t bytes{};
    float maxMemory{};
};
Schedule estimateCampaign(const fs::path& file);
void campaign(const fs::path& file, const fs::path& output, bool resume, const RunOptions& options = {});
void report(const std::vector<fs::path>& roots);
void runSingle(const fs::path& input, const fs::path& dest, const RunOptions& options = {});
struct GpuLease
{
    void* handle{};
    GpuLease();
    ~GpuLease();
    GpuLease(const GpuLease&) = delete;
};
} // namespace spiralwake
