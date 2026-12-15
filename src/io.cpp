#include "lab.hpp"
#include <windows.h>
#include <hdf5.h>
#include <fstream>
#include <format>
#include <stdexcept>
#include <algorithm>
namespace spiralwake
{
GpuLease::GpuLease()
{
    handle = CreateMutexW(nullptr, FALSE, L"Local\\SpiralWakeSimulation");
    if (!handle)
        throw std::runtime_error("Cannot create simulation lock");
    DWORD status = WaitForSingleObject(handle, 0);
    if (status != WAIT_OBJECT_0 && status != WAIT_ABANDONED)
    {
        CloseHandle(handle);
        handle = nullptr;
        throw std::runtime_error("Another SpiralWake physics job is active. Pause it first.");
    }
}
GpuLease::~GpuLease()
{
    if (handle)
    {
        ReleaseMutex(handle);
        CloseHandle(handle);
    }
}
std::string readText(const fs::path& p)
{
    std::ifstream file(p, std::ios::binary);
    if (!file)
        throw std::runtime_error("Cannot read " + p.string());
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}
void atomicText(const fs::path& p, const std::string& data)
{
    auto tmp = p;
    tmp += ".partial";
    std::ofstream o(tmp, std::ios::binary);
    o.exceptions(std::ios::failbit | std::ios::badbit);
    o << data;
    o.close();
    fs::rename(tmp, p);
}
namespace
{
struct Header
{
    std::uint64_t magic = 0x315257534b415753ULL, tick{};
    float time{};
    unsigned count{};
};
struct Object
{
    hid_t id;
    herr_t (*release)(hid_t);
    Object(hid_t i, herr_t (*r)(hid_t)) : id(i), release(r)
    {
        if (i < 0)
            throw std::runtime_error("Cannot create HDF5 object");
    }
    Object(const Object&) = delete;
    ~Object() { release(id); }
};
void dataset(hid_t parent, const char* name, hid_t type, const void* values,
             std::initializer_list<hsize_t> dims)
{
    Object space(H5Screate_simple(int(dims.size()), dims.begin(), nullptr), H5Sclose);
    Object data(H5Dcreate2(parent, name, type, space.id, H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT), H5Dclose);
    if (H5Dwrite(data.id, type, H5S_ALL, H5S_ALL, H5P_DEFAULT, values) < 0)
        throw std::runtime_error("Cannot write HDF5 dataset");
}
} // namespace
void saveReplay(const fs::path& p, const Recording& frame)
{
    auto tmp = p;
    tmp += ".partial";
    std::ofstream o(tmp, std::ios::binary);
    o.exceptions(std::ios::failbit | std::ios::badbit);
    Header h;
    h.tick = frame.tick;
    h.time = frame.time;
    h.count = unsigned(frame.tracks.size());
    o.write(reinterpret_cast<const char*>(&h), sizeof h);
    for (auto& t : frame.tracks)
    {
        o.write(reinterpret_cast<const char*>(&t.id), 4);
        o.write(reinterpret_cast<const char*>(&t.p), 16);
        o.write(reinterpret_cast<const char*>(&t.v), 16);
    }
    o.close();
    fs::rename(tmp, p);
}
Recording readReplay(const fs::path& p)
{
    std::ifstream in(p, std::ios::binary);
    in.exceptions(std::ios::failbit | std::ios::badbit);
    Header h;
    in.read(reinterpret_cast<char*>(&h), sizeof h);
    if (h.magic != Header{}.magic || !h.count || h.count > maxParticles ||
        fs::file_size(p) != sizeof h + h.count * 36ull)
        throw std::runtime_error("Corrupt replay");
    Recording out{h.tick, h.time};
    out.tracks.resize(h.count);
    for (auto& t : out.tracks)
    {
        in.read(reinterpret_cast<char*>(&t.id), 4);
        in.read(reinterpret_cast<char*>(&t.p), 16);
        in.read(reinterpret_cast<char*>(&t.v), 16);
        if (t.id >= maxParticles || !std::isfinite(t.p.x + t.p.y + t.p.z + t.v.x + t.v.y + t.v.z))
            throw std::runtime_error("Invalid replay particle");
    }
    return out;
}
// One HDF5 file per recovery interval. A restart rebuilds only the unfinished interval.
void archive(const fs::path& path, const std::string& meta, const Survey& s, std::span<const Track> tracks)
{
    auto u8 = path.u8string();
    auto name = reinterpret_cast<const char*>(u8.c_str());
    bool create = !fs::exists(path);
    Object file(create ? H5Fcreate(name, H5F_ACC_TRUNC, H5P_DEFAULT, H5P_DEFAULT)
                       : H5Fopen(name, H5F_ACC_RDWR, H5P_DEFAULT),
                H5Fclose);
    if (create)
    {
        dataset(file.id, "metadata_json", H5T_NATIVE_UCHAR, meta.data(), {meta.size()});
        std::string fields = "R_kpc,mass_1e10Msun,surface_mass_per_kpc2,Vc_kms,kappa_kms_per_kpc,Q,sigmaR_"
                             "local_kms,sigmaT_kms,sigmaZ_kms,z_kpc,height_kpc,count";
        dataset(file.id, "ring_columns", H5T_NATIVE_UCHAR, fields.data(), {fields.size()});
    }
    auto key = std::format("Myr_{:.6f}", s.time);
    Object group(H5Gcreate2(file.id, key.c_str(), H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT), H5Gclose);
    float radial[bins][12], fourier[bins][modes][4], flow[bins][sectors][3];
    for (int j = 0; j < bins; j++)
    {
        auto& b = s.rings[j];
        float row[] = {b.radius, b.mass,   b.density, b.speed, b.kappa,  b.q,
                       b.sigmaR, b.sigmaT, b.sigmaZ,  b.mid,   b.height, b.count};
        std::copy_n(row, 12, radial[j]);
        for (int k = 0; k < modes; k++)
        {
            float x[] = {b.amplitude[k], b.phase[k], b.pattern[k], b.pitch[k]};
            std::copy_n(x, 4, fourier[j][k]);
        }
        for (int k = 0; k < sectors; k++)
        {
            auto& cell = s.grid[j][k];
            flow[j][k][0] = float(cell.count);
            flow[j][k][1] = cell.mass ? float(cell.vr / cell.mass) : unavailable;
            flow[j][k][2] = std::sqrt(cell.variance());
        }
    }
    auto id = group.id;
    dataset(id, "rings", H5T_NATIVE_FLOAT, radial, {bins, 12});
    dataset(id, "amplitude_phaseRad_speedKmsKpc_pitchDeg", H5T_NATIVE_FLOAT, fourier, {bins, modes, 4});
    dataset(id, "count_meanVr_sigmaR", H5T_NATIVE_FLOAT, flow, {bins, sectors, 3});
    dataset(id, "migration_mass", H5T_NATIVE_FLOAT, s.transport, {bins, bins});
    dataset(id, "net_mass_crossing_since_start", H5T_NATIVE_FLOAT, s.flux, {bins});
    if (!tracks.empty())
    {
        std::vector<unsigned> ids;
        std::vector<Vec> data;
        for (auto& t : tracks)
        {
            ids.push_back(t.id);
            data.push_back(t.p);
            data.push_back(t.v);
        }
        dataset(id, "particle_id", H5T_NATIVE_UINT, ids.data(), {ids.size()});
        dataset(id, "xyz_mass_vxyz_group", H5T_NATIVE_FLOAT, data.data(), {ids.size(), 8});
    }
    if (H5Fflush(file.id, H5F_SCOPE_LOCAL) < 0)
        throw std::runtime_error("HDF5 flush failed");
}
} // namespace spiralwake
