#include "render.hpp"
#include <GL/glew.h>
#include <imgui.h>
#include <implot.h>
#include <algorithm>
#include <format>
#include <numbers>
#include <stdexcept>
namespace spiralwake
{
namespace ui = ImGui;
namespace plot = ImPlot;
namespace
{
constexpr auto cyan = ImVec4(.36f, .88f, .95f, 1);
constexpr auto gold = ImVec4(1, .78f, .45f, 1);
constexpr float pi = std::numbers::pi_v<float>;
float dist(Vec p, Vec q)
{
    return std::hypot(p.x - q.x, p.y - q.y, p.z - q.z);
}
Readout measure(State state, std::vector<Vec> acceleration, Survey previous, bool inner)
{
    Readout d;
    d.s = inspect(state, acceleration, previous.width ? &previous : nullptr, inner);
    auto& s = d.s;
    auto& c = state.scene.groups[0];
    d.dots = sample(state, 300000);
    d.extra.reserve(state.pos.size() * 2);
    float haloMass[2][bins][sectors]{};
    auto haloIndex = [&](Vec p, Vec center) {
        float x = p.x - center.x, y = p.y - center.y;
        int k = std::min(bins - 1, int(std::hypot(x, y) / (3 * c.haloScale) * bins));
        int j = std::clamp(int((std::atan2(y, x) + pi) * sectors / (2 * pi)), 0, sectors - 1);
        return std::pair{k, j};
    };
    Vec centers[] = {s.frame.center, s.haloCenter};
    for (size_t i = 0; i < state.pos.size(); i++)
        if (state.vel[i].w == -1)
            for (int f = 0; f < 2; f++)
            {
                auto [k, j] = haloIndex(state.pos[i], centers[f]);
                haloMass[f][k][j] += state.pos[i].w;
            }
    for (auto& frame : haloMass)
        for (auto& ring : frame)
        {
            float sum = 0;
            for (float v : ring)
                sum += v;
            for (float& v : ring)
                v = sum > 0 ? v * sectors / sum - 1 : 0;
        }
    for (size_t i = 0; i < state.pos.size(); i++)
    {
        auto p = state.pos[i], v = state.vel[i], a = acceleration[i];
        auto o = project(s.frame, p, v);
        Vec old =
            state.birth.empty() ? Vec{unavailable, unavailable, unavailable, unavailable} : state.birth[i];
        int k = std::min(bins - 1, int(o.radius / s.width)),
            j = std::clamp(int((o.phi + pi) * sectors / (2 * pi)), 0, sectors - 1);
        float potential = a.w;
        for (auto& h : state.halos)
            potential += h.pos.w / (dist(p, h.pos) + h.vel.w);
        float diff = v.w == 1 ? s.guide(o.angular) - old.z : unavailable;
        d.extra.push_back({old.x, o.angular - old.y, diff, potential * kms * kms});
        auto& ring = s.rings[k];
        float residual = ring.mass > 0 ? float(s.grid[k][j].mass * sectors / ring.mass - 1) : 0, halo = 0;
        if (v.w < 0)
        {
            auto [r, t] = haloIndex(p, centers[0]);
            residual = haloMass[0][r][t];
            auto [q, u] = haloIndex(p, centers[1]);
            halo = haloMass[1][q][u];
        }
        d.extra.push_back({ring.sigmaR, kms * kms * std::hypot(a.x, a.y, a.z), residual, halo});
    }
    d.birth = std::move(state.birth);
    return d;
}
} // namespace
Research::Research()
{
    glGenBuffers(1, &attributes);
}
Research::~Research()
{
    glDeleteBuffers(1, &attributes);
}
void Research::reset()
{
    if (pending.valid())
        pending.wait();
    pending = {};
    data = {};
    picked.clear();
    trail.clear();
    times.clear();
    local.clear();
    annular.clear();
    streaming.clear();
    signals.clear();
    phases.clear();
    sampled = traced = UINT64_MAX;
    last = {};
}
void Research::bind(unsigned vao)
{
    glBindVertexArray(vao);
    for (unsigned i = 2; i <= 3; i++)
    {
        if (!data.extra.empty())
        {
            glBindBuffer(GL_ARRAY_BUFFER, attributes);
            glEnableVertexAttribArray(i);
            glVertexAttribPointer(i, 4, GL_FLOAT, GL_FALSE, 2 * sizeof(Vec),
                                  reinterpret_cast<void*>((i - 2) * sizeof(Vec)));
        }
        else
            glDisableVertexAttribArray(i);
    }
}
void Research::sampleGpu(Gpu& gpu, bool need)
{
    using namespace std::chrono;
    if (pending.valid() && pending.wait_for(0s) == std::future_status::ready)
    {
        data = pending.get();
        auto& s = data.s;
        if (!data.birth.empty() && s.time == 0)
            gpu.remember(data.birth);
        glBindBuffer(GL_ARRAY_BUFFER, attributes);
        glBufferData(GL_ARRAY_BUFFER, data.extra.size() * sizeof(Vec), data.extra.data(), GL_DYNAMIC_DRAW);
        if (glGetError() != GL_NO_ERROR)
        {
            data.extra.clear();
            throw std::runtime_error("Insufficient memory for science overlays");
        }
        if (times.size() >= 300)
        {
            for (auto* list : {&times, &local, &annular, &streaming})
                list->erase(list->begin());
            signals.erase(signals.begin(), signals.begin() + bins * modes);
            phases.erase(phases.begin(), phases.begin() + bins * modes);
        }
        times.push_back(s.time);
        local.push_back(s.local);
        annular.push_back(s.annular);
        streaming.push_back(s.streaming);
        for (auto& ring : s.rings)
            for (int m = 0; m < modes; m++)
            {
                signals.push_back(ring.amplitude[m]);
                phases.push_back(ring.phase[m]);
            }
    }
    auto now = steady_clock::now();
    if (picked.empty())
        gpu.trace(picked);
    else if (gpu.tick() != traced)
    {
        auto values = gpu.trace(picked);
        for (size_t i = 0; i < values.size(); i += picked.size())
        {
            if (trail.size() >= Gpu::trailLength)
                trail.pop_front();
            trail.emplace_back(values.begin() + i, values.begin() + i + picked.size());
        }
        traced = gpu.tick();
    }
    if (!need || pending.valid() || sampled == gpu.tick() || now - last < 400ms)
        return;
    auto state = gpu.snapshot();
    auto a = gpu.accelerations();
    sampled = gpu.tick();
    last = now;
    pending = std::async(std::launch::async, measure, std::move(state), std::move(a), data.s, inner);
}
void Research::select(unsigned id)
{
    picked = {id};
    trail.clear();
    traced = UINT64_MAX;
}
void Research::overlay(glm::mat4 matrix, float left, float w, float h)
{
    auto screen = [&](Vec v) {
        auto p = matrix * glm::vec4(v.x, v.y, v.z, 1);
        return ImVec2(left + (1 + p.x / p.w) * w * .5f, (1 - p.y / p.w) * h * .5f);
    };
    auto& io = ui::GetIO();
    auto mouse = io.MousePos;
    if (!io.WantCaptureMouse && ui::IsMouseClicked(0) && io.KeyShift && mouse.x > left && mouse.x < left + w)
    {
        float best = 144;
        for (auto& t : data.dots)
        {
            if (t.v.w < 0)
                continue;
            auto p = screen(t.p);
            float d = (p.x - mouse.x) * (p.x - mouse.x) + (p.y - mouse.y) * (p.y - mouse.y);
            if (d < best)
            {
                select(t.id);
                best = d;
            }
        }
    }
    if (trail.empty())
        return;
    auto* draw = ui::GetBackgroundDrawList();
    draw->PushClipRect({left, 0}, {left + w, h});
    for (size_t i = 0; i < trail.back().size(); i++)
    {
        auto p = screen(trail.back()[i]);
        draw->AddCircleFilled(p, i == 0 ? 4.f : 2.f, IM_COL32(255, 218, 122, 230));
        if (i < 32)
            for (size_t k = 1; k < trail.size(); k++)
                draw->AddLine(screen(trail[k - 1][i]), screen(trail[k][i]), IM_COL32(232, 178, 96, 160), 1.f);
    }
    draw->PopClipRect();
}
void Research::plots(const Scene& scene)
{
    ui::TextColored(cyan, "RESEARCH   /   PRIMARY DISK");
    if (data.dots.empty())
    {
        ui::TextDisabled("Sampling positions and velocities...");
        return;
    }
    auto& s = data.s;
    if (s.maxAccel > 0 && scene.dt / (1 << scene.levels) > myr * std::sqrt(.05f * scene.epsilon / s.maxAccel))
        ui::TextColored(gold, "Check the timestep near dense regions");
    if (s.width > 0 && scene.epsilon > scene.groups.front().height * .5f)
        ui::TextColored(gold, "Softening exceeds half the disk scale height");
    ui::Text("%.2f Myr     m = %d     outer A2  %.3f", s.time, s.dominant, s.outer);
    if (ui::Checkbox("Recenter on inner disk", &inner))
    {
        reset();
        return;
    }
    ui::Combo("View", &page, "Kinematics\0Phase space\0Spiral structure\0Migration\0Dark halo\0Star tracker\0");
    int n = int(times.size());
    auto line = [&](const char* title, const char* yLabel, auto accessor) {
        if (plot::BeginPlot(title, {-1, 193}, ImPlotFlags_NoLegend))
        {
            float x[bins], y[bins];
            for (int k = 0; k < bins; k++)
            {
                x[k] = s.rings[k].radius;
                y[k] = accessor(s.rings[k]);
            }
            plot::SetupAxes("Radius (kpc)", yLabel, ImPlotAxisFlags_AutoFit, ImPlotAxisFlags_AutoFit);
            plot::PlotLine("##series", x, y, bins);
            plot::EndPlot();
        }
    };
    if (page == 0)
    {
        ui::TextColored(gold, "Local dispersion   %.2f km/s", s.local);
        ui::Text("Streaming   %.2f km/s    Height   %.3f kpc", s.streaming, s.thickness);
        if (n > 1 && plot::BeginPlot("Radial motion", {-1, 208}))
        {
            plot::SetupAxes("Time (Myr)", "km/s", ImPlotAxisFlags_AutoFit, ImPlotAxisFlags_AutoFit);
            plot::PlotLine("Local", times.data(), local.data(), n);
            plot::PlotLine("Whole rings", times.data(), annular.data(), n);
            plot::PlotLine("Streaming", times.data(), streaming.data(), n);
            plot::EndPlot();
        }
        line("Circular velocity", "km/s", [](auto& b) { return b.speed; });
        line("Stellar stability", "Toomre Q", [](auto& b) { return b.q; });
        line("Bending", "Mean z (kpc)", [](auto& b) { return b.mid; });
        line("Disk thickness", "rms z (kpc)", [](auto& b) { return b.height; });
        line("Surface density", "10^10 Msun/kpc^2", [](auto& b) { return b.density; });
        line("Vertical dispersion", "km/s", [](auto& b) { return b.sigmaZ; });
        line("Azimuthal dispersion", "km/s", [](auto& b) { return b.sigmaT; });
        line("Epicyclic frequency", "km/s/kpc", [](auto& b) { return b.kappa; });
    }
    else if (page == 1)
    {
        const char* names[] = {"R (kpc)",   "vR (km/s)",       "z (kpc)",  "vT (km/s)",         "Lz (kpc km/s)",
                               "vz (km/s)", "R initial (kpc)", "Rg (kpc)", "E initial (km/s)^2"};
        ui::Combo("Horizontal", &xAxis, names, 9);
        ui::Combo("Vertical", &yAxis, names, 9);
        ui::SliderFloat("Radius", &radius, 0, 25, "%.1f kpc");
        ui::SliderFloat("Half width", &window, .1f, 25, "%.1f kpc");
        ui::SliderFloat("Azimuth", &sector, 2, 180, "+/- %.0f deg");
        ui::Checkbox("Log density", &logarithmic);
        ui::SameLine();
        ui::Checkbox("Residual", &phaseResidual);
        float lower[] = {0, -200, -2, -300, -5000, -120, 0, 0, -240000},
              upper[] = {20, 200, 2, 300, 5000, 120, 20, 20, 0};
        constexpr int res = 96;
        static std::vector<float> image(res * res);
        std::fill(image.begin(), image.end(), 0.f);
        int count = 0;
        auto pair = [&](const Track& t, float& x, float& y) {
            auto o = project(s.frame, t.p, t.v);
            if (t.v.w != 1 || std::abs(o.radius - radius) > window || std::abs(o.phi) > sector * pi / 180)
                return false;
            auto init = data.birth.empty() ? Vec{unavailable, 0, 0, unavailable} : data.birth[t.id];
            float values[] = {o.radius,   o.radial, o.height,           o.tangent, o.angular,
                              o.vertical, init.x,   s.guide(o.angular), init.w};
            x = values[xAxis];
            y = values[yAxis];
            return x >= lower[xAxis] && x < upper[xAxis] && y >= lower[yAxis] && y < upper[yAxis];
        };
        for (auto& t : data.dots)
        {
            float x, y;
            if (!pair(t, x, y))
                continue;
            int i = std::clamp(int(res * (x - lower[xAxis]) / (upper[xAxis] - lower[xAxis])), 0, res - 1);
            int j = std::clamp(int(res * (y - lower[yAxis]) / (upper[yAxis] - lower[yAxis])), 0, res - 1);
            image[(res - 1 - j) * res + i]++;
            count++;
        }
        if (logarithmic)
            for (float& x : image)
                x = std::log1p(x);
        if (phaseResidual)
        {
            auto src = image;
            for (int y = 3; y < res - 3; y++)
                for (int x = 3; x < res - 3; x++)
                {
                    float sum = 0;
                    for (int j = -3; j <= 3; j++)
                        for (int i = -3; i <= 3; i++)
                            sum += src[(y + j) * res + x + i];
                    image[y * res + x] -= sum / 49;
                }
        }
        ui::Text("%d samples    Shift + click to select", count);
        if (plot::BeginPlot("##phase", {-1, 370}, ImPlotFlags_NoLegend))
        {
            plot::SetupAxes(names[xAxis], names[yAxis]);
            plot::SetupAxesLimits(lower[xAxis], upper[xAxis], lower[yAxis], upper[yAxis], ImPlotCond_Once);
            plot::PushColormap(phaseResidual ? ImPlotColormap_RdBu : ImPlotColormap_Viridis);
            plot::PlotHeatmap("##density", image.data(), res, res, 0, 0, nullptr, {lower[xAxis], lower[yAxis]},
                              {upper[xAxis], upper[yAxis]});
            plot::PopColormap();
            if (plot::IsPlotHovered() && ui::GetIO().KeyShift && ui::IsMouseClicked(0))
            {
                auto cursor = plot::GetPlotMousePos();
                float best = .01f;
                for (auto& t : data.dots)
                {
                    float x, y;
                    if (pair(t, x, y))
                    {
                        float d = std::hypot((x - float(cursor.x)) / (upper[xAxis] - lower[xAxis]),
                                             (y - float(cursor.y)) / (upper[yAxis] - lower[yAxis]));
                        if (d < best)
                        {
                            select(t.id);
                            best = d;
                        }
                    }
                }
            }
            plot::EndPlot();
        }
    }
    else if (page == 2)
    {
        ui::SliderInt("Mode", &mode, 1, 12);
        ui::Text("Inner A2 %.3f   Angle %.1f deg", s.bar, s.barAngle * 180 / pi);
        if (s.coherent >= 3)
            ui::Text("Bar candidate %.2f kpc   CR %.2f kpc", s.barRadius, s.corotation);
        else
            ui::TextDisabled("No persistent inner bar detected");
        int m = mode - 1;
        std::vector<float> map(n * bins);
        for (int j = 0; j < n; j++)
            for (int i = 0; i < bins; i++)
                map[(bins - i - 1) * n + j] = signals[(j * bins + i) * modes + m];
        if (n >= 2 && plot::BeginPlot("Mode history", {-1, 202}, ImPlotFlags_NoLegend))
        {
            plot::SetupAxes("Sample", "kpc", ImPlotAxisFlags_AutoFit, ImPlotAxisFlags_AutoFit);
            plot::PushColormap(ImPlotColormap_Plasma);
            plot::PlotHeatmap("##m", map.data(), bins, n, 0, .4, nullptr, {0, 0}, {double(n), bins * s.width});
            plot::PopColormap();
            plot::EndPlot();
        }
        if (n > 8 && times.back() - times.front() > 25)
        {
            constexpr int ns = 64;
            // Direct transform on actual, potentially nonuniform GUI sample times.
            static std::vector<float> power(ns * bins);
            static int lastMode = 0;
            static float epoch = -1;
            if (mode != lastMode || times.back() != epoch)
            {
                for (int f = 0; f < ns; f++)
                    for (int ring = 0; ring < bins; ring++)
                    {
                        float re = 0, im = 0, weight = 0;
                        for (int t = 0; t < n; t++)
                        {
                            int index = (t * bins + ring) * modes + m;
                            if (!std::isfinite(phases[index]))
                                continue;
                            float angle = mode * (phases[index] - f * 2 * (times[t] - times[0]) / 977.7922f);
                            float w = .5f - .5f * std::cos(2 * pi * t / (n - 1));
                            float a = w * signals[index];
                            weight += w;
                            re += a * std::cos(angle);
                            im += a * std::sin(angle);
                        }
                        power[(ns - 1 - f) * bins + ring] = weight > 2 ? std::hypot(re, im) / weight : 0;
                    }
                epoch = times.back();
                lastMode = mode;
            }
            if (plot::BeginPlot("Pattern spectrum", {-1, 220}, ImPlotFlags_NoLegend))
            {
                plot::SetupAxes("Radius (kpc)", "km/s/kpc");
                plot::PushColormap(ImPlotColormap_Plasma);
                plot::PlotHeatmap("##power", power.data(), ns, bins, 0, .35, nullptr, {0, 0},
                                  {bins * s.width, 128});
                plot::PopColormap();
                plot::EndPlot();
            }
        }
        line("Mode amplitude", "A", [m](auto& b) { return b.amplitude[m]; });
        line("Pattern speed", "km/s/kpc", [m](auto& b) { return b.pattern[m]; });
        line("Pitch angle", "degrees", [m](auto& b) { return b.pitch[m]; });
    }
    else if (page == 3)
    {
        if (data.birth.empty())
            ui::TextWrapped("Birth history unavailable for older checkpoints.");
        ui::Text("Mean |dRg|  %.3f kpc    %.1f%% usable", s.migration, s.fraction * 100);
        if (plot::BeginPlot("Transport", {-1, 340}, ImPlotFlags_NoLegend))
        {
            plot::SetupAxes("Current Rg (kpc)", "Initial Rg (kpc)");
            float map[bins * bins];
            for (int i = 0; i < bins; i++)
                for (int j = 0; j < bins; j++)
                    map[(bins - i - 1) * bins + j] = std::log1p(s.transport[i][j] * 10000);
            plot::PushColormap(ImPlotColormap_Viridis);
            plot::PlotHeatmap("##matrix", map, bins, bins, 0, 0, nullptr, {0, 0},
                              {bins * s.width, bins * s.width});
            plot::PopColormap();
            plot::EndPlot();
        }
        ui::TextWrapped("Guiding radii assume nearly circular orbits in an axisymmetric potential. Treat "
                        "strong encounters with caution.");
        if (plot::BeginPlot("Net mass crossing since start", {-1, 196}, ImPlotFlags_NoLegend))
        {
            plot::SetupAxes("Radius (kpc)", "10^10 Msun");
            plot::PlotLine("Flux", s.flux, bins, s.width, s.width);
            plot::EndPlot();
        }
    }
    else if (page == 4)
    {
        ui::Text("Separation   %.2f kpc", s.distance);
        if (std::isfinite(s.haloShift))
        {
            ui::Text("Center offset   %.2f kpc", s.haloShift);
            ui::Text("Dipole   %.4f    Quadrupole   %.4f", s.dipole, s.quadrupole);
            ui::Text("Halo angular momentum   %.1f", s.haloJ);
        }
        else
            ui::TextDisabled("Select a live halo for wake measurements");
        ui::Text("Stellar angular momentum   %.1f", s.diskJ);
        ui::TextWrapped("Use halo residual colors to see deviations from each ring's mean density.");
    }
    else
    {
        ui::TextWrapped("Shift + click a star in the simulation or phase plot to follow it.");
        if (!picked.empty())
        {
            unsigned id = picked.front();
            for (auto& t : data.dots)
                if (t.id == id)
                {
                    auto o = project(s.frame, t.p, t.v);
                    ui::TextColored(gold, "#%u   %s", id, population(scene, id).c_str());
                    ui::Text("XYZ    %.2f  %.2f  %.2f kpc", t.p.x, t.p.y, t.p.z);
                    ui::Text("V    %.1f  %.1f  %.1f km/s", t.v.x * kms, t.v.y * kms, t.v.z * kms);
                    ui::Text("R   %.2f kpc   Rg   %.2f kpc", o.radius, s.guide(o.angular));
                    if (!data.birth.empty())
                        ui::Text("Initial R   %.2f   dLz   %.2f", data.birth[id].x,
                                 o.angular - data.birth[id].y);
                    ui::Checkbox("Center on particle", &track);
                    ui::SliderInt("Neighbors", &region, 8, 2048);
                    if (ui::Button("Follow my neighborhood"))
                    {
                        std::vector<std::pair<float, unsigned>> distances;
                        for (auto& q : data.dots)
                            if (q.id != id && q.v.w == t.v.w)
                                distances.emplace_back(dist(q.p, t.p), q.id);
                        auto count = std::min(distances.size(), size_t(region));
                        std::partial_sort(distances.begin(), distances.begin() + count, distances.end());
                        select(id);
                        for (size_t j = 0; j < count; j++)
                            picked.push_back(distances[j].second);
                    }
                    ui::Text("%zu selected", picked.size());
                    if (ui::Button("Clear selection"))
                    {
                        picked.clear();
                        trail.clear();
                        track = false;
                    }
                    break;
                }
        }
    }
}
void Playback::close()
{
    files.clear();
    frame = {};
    index = -1;
    if (vao)
        glDeleteVertexArrays(1, &vao);
    if (buffer)
        glDeleteBuffers(1, &buffer);
    vao = buffer = 0;
}
Playback::~Playback()
{
    close();
}
void Playback::open(const fs::path& p)
{
    close();
    for (auto& entry : fs::directory_iterator(p.parent_path()))
        if (entry.path().extension() == ".swr")
            files.push_back(entry.path());
    std::ranges::sort(files);
    glGenVertexArrays(1, &vao);
    glGenBuffers(1, &buffer);
    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, buffer);
    for (int i = 0; i < 2; i++)
    {
        glEnableVertexAttribArray(i);
        glVertexAttribPointer(i, 4, GL_FLOAT, GL_FALSE, 2 * sizeof(Vec),
                              reinterpret_cast<void*>(i * sizeof(Vec)));
    }
    try
    {
        seek(int(std::find(files.begin(), files.end(), p) - files.begin()));
    }
    catch (...)
    {
        close();
        throw;
    }
}
void Playback::seek(int step)
{
    if (files.empty() || step == index)
        return;
    auto next = readReplay(files.at(step));
    std::vector<Vec> data;
    data.reserve(2 * next.tracks.size());
    for (auto& t : next.tracks)
    {
        data.push_back(t.p);
        data.push_back(t.v);
    }
    glBindBuffer(GL_ARRAY_BUFFER, buffer);
    glBufferData(GL_ARRAY_BUFFER, data.size() * sizeof(Vec), data.data(), GL_STREAM_DRAW);
    frame = std::move(next);
    index = step;
}
void legend(int color, float start, float height, float units, bool perspective)
{
    auto* list = ui::GetBackgroundDrawList();
    const char* labels[] = {"Surface density",
                            "Speed  0 to 305 km/s",
                            "Parent galaxy",
                            "Birth radius  0 to 18 kpc",
                            "Radius  0 to 18 kpc",
                            "Sightline  +/- 250 km/s",
                            "Radial  +/- 150 km/s",
                            "Vertical  +/- 100 km/s",
                            "dLz  +/- 500 kpc km/s",
                            "dRg  +/- 4 kpc",
                            "Local dispersion  0 to 100 km/s",
                            "Stellar residual  +/- 100%",
                            "Halo density",
                            "Halo residual  +/- 100%",
                            "Metallicity  -1 to 0 dex",
                            "Potential  -240000 to 0 (km/s)^2",
                            "Acceleration  0 to 30000 (km/s)^2/kpc",
                            "Halo residual in disk frame"};
    float y = height - 50;
    if (color >= 3 && color != 12)
    {
        list->AddRectFilledMultiColor({start, y}, {start + 72, y + 5}, IM_COL32(50, 145, 249, 255),
                                      IM_COL32_WHITE, IM_COL32_WHITE, IM_COL32(50, 145, 249, 255));
        list->AddRectFilledMultiColor({start + 72, y}, {start + 144, y + 5}, IM_COL32_WHITE,
                                      IM_COL32(253, 127, 55, 255), IM_COL32(253, 127, 55, 255), IM_COL32_WHITE);
    }
    list->AddText({start, y + 9}, IM_COL32(189, 208, 229, 255), labels[color]);
    if (!perspective)
    {
        float size = std::pow(10.f, std::floor(std::log10(units * 115.f)));
        if (size / units < 35)
            size *= 2;
        list->AddLine({start, y - 26}, {start + size / units, y - 26}, IM_COL32_WHITE, 2);
        list->AddText({start, y - 47}, IM_COL32_WHITE, std::format("{:.3g} kpc", size).c_str());
    }
}
} // namespace spiralwake
