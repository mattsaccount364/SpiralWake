#pragma once
#include "lab.hpp"
#include <glm/glm.hpp>
#include <future>
#include <chrono>
#include <deque>
namespace spiralwake
{
struct Readout
{
    Survey s;
    std::vector<Track> dots;
    std::vector<Vec> birth, extra;
};
struct Research
{
    std::future<Readout> pending;
    Readout data;
    std::vector<unsigned> picked;
    std::deque<std::vector<Vec>> trail;
    std::chrono::steady_clock::time_point last{};
    bool open = false, inner = true, logarithmic = true, phaseResidual = false, track = false;
    int page{}, mode = 2, xAxis = 2, yAxis = 5, region = 256;
    float radius = 8, window = 1, sector = 180, width = 415;
    std::uint64_t sampled = UINT64_MAX, traced = UINT64_MAX;
    std::vector<float> times, local, annular, streaming, signals, phases;
    unsigned attributes{};
    Research();
    ~Research();
    void reset();
    void sampleGpu(Gpu&, bool need);
    void bind(unsigned vao);
    void plots(const Scene&);
    void overlay(glm::mat4, float start, float width, float height);
    void select(unsigned);
};
struct Playback
{
    std::vector<fs::path> files;
    Recording frame;
    unsigned vao{}, buffer{};
    int index = -1;
    void open(const fs::path&);
    void seek(int);
    void close();
    ~Playback();
};
void legend(int color, float start, float height, float units, bool perspective);
} // namespace spiralwake
