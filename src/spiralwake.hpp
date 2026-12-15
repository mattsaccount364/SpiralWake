#pragma once
#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace spiralwake
{
namespace fs = std::filesystem;
// G = 1 in these units. The editor, model files and user-facing labels use physical units.
inline constexpr float kms = 207.386f, myr = 977.7922f / kms;
inline constexpr int maxGroups = 16, maxParticles = 32'000'000, bins = 32;
struct alignas(16) Vec
{
    float x{}, y{}, z{}, w{};
};
struct Halo
{
    Vec pos, vel;
}; // mass in pos.w, Hernquist scale radius in vel.w
enum class Solver
{
    Auto,
    Direct,
    Tree
};
enum class Kind
{
    Disk,
    Cluster,
    Dwarf
};
struct Component
{
    Kind kind = Kind::Disk;
    int count = 150000, dark = 600000;
    float mass = 5, radius = 3, height = .3f, spin = 1, q = 1.5f;
    float haloMass = 100, haloScale = 30, tilt = 0, azimuth = 0, dispersion = 12;
    std::array<float, 3> position{}, velocity{};
};
struct Scene
{
    std::string name = "Isolated disk";
    std::vector<Component> groups{Component{}};
    bool planar = false, live = false;
    unsigned seed = 2003;
    float dt = .25f, epsilon = .075f, theta = .4f;
    Solver solver = Solver::Auto;
};
struct State
{
    Scene scene;
    std::uint64_t tick{};
    std::vector<Vec> pos, vel; // positive vel.w = group index + 1, negative for dark matter
    std::vector<Halo> halos;
    void reserve(int n)
    {
        pos.reserve(n);
        vel.reserve(n);
    }
};
struct Ring
{
    float mass{}, count{}, vr{}, vr2{}, z2{}, vt{};
    float cosM[6]{}, sinM[6]{};
};
struct Stats
{
    Vec momentum{}, center{};
    float energy{}, kinetic{}, lz{}, diskLz{};
    Ring ring[bins]{};
};
inline constexpr const char* presets[] = {"Isolated galaxy",  "Prograde flyby", "Retrograde flyby", "Cold disk",
                                          "Galaxy collision", "Classic 2003",   "Cold collapse"};
Scene preset(int index, bool live = false);
int validate(const Scene&);
void validate(const State&);
void saveScene(const Scene&, const fs::path&);
Scene readScene(const fs::path&);
void saveState(const State&, const fs::path&);
State readState(const fs::path&);
State generate(const Scene&, const fs::path& cache);
State sampleCluster(const Component&, unsigned seed, bool planar);
void append(State&, const State&, int group);
std::string modelKey(const Component&, bool live, unsigned seed);
State equilibrium(const Component&, bool live, unsigned seed);
struct Timings
{
    float build{}, gravity{}, step{};
};
class Gpu
{
    struct Impl;
    std::unique_ptr<Impl> p;

  public:
    explicit Gpu(const State&);
    ~Gpu();
    Gpu(const Gpu&) = delete;
    void step();
    bool ready() const;
    void wait() const;
    std::uint64_t tick() const;
    Solver solver() const;
    Timings timings() const;
    static std::size_t freeBytes();
    State snapshot() const;
    std::vector<Vec> accelerations() const;
    Stats analyze(int disk = 0) const;
    void attach(unsigned glBuffer, int slot);
    void render(int slot, bool showDark) const;
};
void selectGlDevice();
} // namespace spiralwake
