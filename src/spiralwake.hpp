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
    Tree,
    Cooperative
};
enum class Kind
{
    Disk,
    Cluster,
    Dwarf,
    Plummer,
    Point
};
enum class Profile
{
    Hernquist,
    Core,
    NFW
};
struct Component
{
    Kind kind = Kind::Disk;
    int count = 150000, dark = 600000;
    float mass = 5, radius = 3, height = .3f, spin = 1, q = 1.5f;
    float haloMass = 100, haloScale = 30, tilt = 0, azimuth = 0, dispersion = 12;
    // haloMode = inherit, smooth, live. Additional populations share this galaxy's potential.
    int haloMode = 0;
    Profile profile = Profile::Hernquist;
    int thick = 0, bulge = 0, envelope = 0;
    float thickMass = .6f, thickHeight = .9f, thickRadius = 3.5f, thickQ = 2, bulgeMass = .6f, bulgeScale = .6f,
          envelopeMass = .2f, envelopeScale = 12;
    float central = 0, gradient = -.05f, age = 6, concentration = 12;
    bool plummerBulge = false, counter = false;
    std::array<float, 3> position{}, velocity{};
};
struct Scene
{
    std::string name = "Isolated disk";
    std::vector<Component> groups{Component{}};
    bool planar = false, live = false;
    unsigned seed = 2003;
    float dt = .25f, epsilon = .075f, theta = .4f;
    float darkEpsilon = 0, perturb = 0;
    int levels = 0, batch = 1024;
    bool compensated = false, adaptiveOpening = false, graphs = false;
    Solver solver = Solver::Auto;
};
inline bool galaxy(const Component& c)
{
    return c.kind == Kind::Disk || c.kind == Kind::Dwarf;
}
inline bool responsive(const Component& c, bool live)
{
    return galaxy(c) && (c.haloMode ? c.haloMode == 2 : live);
}
struct State
{
    Scene scene;
    std::uint64_t tick{};
    std::vector<Vec> pos, vel; // positive vel.w = group index + 1, negative for dark matter
    std::vector<Halo> halos;
    // Stable ID is the index in unsorted arrays. Optional birth values: R, Lz, Rg, E.
    std::vector<Vec> birth, positionError, velocityError, lastForce;
    void reserve(int n)
    {
        pos.reserve(n);
        vel.reserve(n);
    }
};
struct Ring
{
    float mass{}, count{}, vr{}, vr2{}, z2{}, vt{};
    float cosM[12]{}, sinM[12]{};
};
struct Stats
{
    Vec momentum{}, center{};
    float energy{}, kinetic{}, lz{}, diskLz{};
    Ring ring[bins]{};
};
inline constexpr const char* presets[] = {
    "Isolated galaxy",   "Prograde flyby",      "Retrograde flyby", "Cold disk",        "Galaxy collision",
    "Classic 2003",      "Cold collapse",       "Grand design",     "Flocculent disk",  "Growing bar",
    "Bar buckling",      "Whirlpool encounter", "Tidal tails",      "Collisional ring", "Polar crossing",
    "Gaia phase spiral", "Magellanic wake",     "Tidal stream",     "Counter-rotation", "Triple encounter",
    "Butterfly effect",  "Milky Way analogue"};
void setProfile(Scene&, int);
void encounter(Component& satellite, const Component& host, float separation, float pericenter, float excess,
               float inclination);
fs::path exeFolder();
State prepare(const Scene&);
std::string describe(const Scene&);
Scene parseScene(const std::string&);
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
    explicit Gpu(const State&, bool background = false, float budgetGiB = 24);
    static std::size_t estimate(const Scene&, bool graphics = false);
    static std::string device();
    void remember(const std::vector<Vec>&);
    static constexpr int trailLength = 160, maxTracked = 2049;
    // Register a selection and drain recent positions in step-major order. Empty IDs stop recording.
    std::vector<Vec> trace(const std::vector<unsigned>& ids);
    std::vector<Vec> sampleForces(const std::vector<unsigned>& ids) const;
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
