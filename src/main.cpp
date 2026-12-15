#include "render.hpp"
#include <implot.h>
#include <atomic>
#include <thread>
#include <sstream>
#include <windows.h>
#include <commdlg.h>
#include <GL/glew.h>
#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>
#include <fstream>
#include <future>
#include <stdexcept>
#include <utility>

using namespace spiralwake;
namespace
{
using namespace std::chrono_literals;
namespace ui = ImGui;
using Clock = std::chrono::steady_clock;
constexpr ImVec4 cyan{.37f, .85f, .91f, 1}, quiet{.58f, .67f, .76f, 1}, gold{1, .74f, .45f, 1};
constexpr auto vertex = R"glsl(#version 460 core
layout(location=0) in vec4 p;
layout(location=1) in vec4 vel;
uniform mat4 camera;
uniform float diameter;
uniform int colorMode;
uniform int mode;
uniform float weight;
layout(location=2) in vec4 birth;
layout(location=3) in vec4 field;
uniform vec3 center,drift,normal,sight;
uniform float gradient;
uniform bool dynamicSize,hideDark;
out vec3 light;
void main(){
    vec3 c=vec3(1.);
    if(colorMode==1){
        float t=clamp(length(vel.xyz)*.68,0.,1.);
        c=mix(vec3(.32,.72,1.),vec3(1.,.57,.21),t);
    } else if(colorMode==2){
        c=.65+.35*cos(6.283185*(.37*abs(vel.w)+vec3(.1,.45,.76)));
    } else if(mode>0)c=vec3(.72,.84,1.);
    bool halo=colorMode==12||colorMode==13||colorMode==17;
    if(vel.w<0)c=vec3(.34,.22,.68);
    vec3 pos=p.xyz-center, v=(vel.xyz-drift)*207.386;
    vec3 r=pos-normal*dot(normal,pos);
    if(colorMode>=3 && colorMode!=12){
        float t=0.;
        if(colorMode==3)t=birth.x/9.-1.;
        if(colorMode==4)t=length(r)/9.-1.;
        if(colorMode==5)t=dot(v,sight)/250.;
        if(colorMode==6)t=dot(v,r)/max(length(r),.00001)/150.;
        if(colorMode==7)t=dot(v,normal)/100.;
        if(colorMode==8)t=birth.y/500.;
        if(colorMode==9)t=birth.z/4.;
        if(colorMode==10)t=field.x/50.-1.;
        if(colorMode==11||colorMode==17)t=field.z;
        if(colorMode==13)t=field.w;
        if(colorMode==14)t=1.+2.*gradient*birth.x;
        if(colorMode==15)t=birth.w/120000.+1.;
        if(colorMode==16)t=field.y/15000.-1.;
        c=isnan(t)?vec3(.12):mix(vec3(.95),t>0.?vec3(1.,.29,.045):vec3(.045,.31,1.),min(abs(t),1.));
    }
    float factor=dynamicSize?clamp(.7+length(r)*.07,.65,2.):1.;
    light=c*(mode==0?1.:weight*p.w/(factor*factor));
    bool hidden=halo?(vel.w!=-1.):(hideDark&&vel.w<0);
    gl_Position=p.w==0||hidden?vec4(3.,3.,3.,1.):camera*vec4(p.xyz,1.);
    gl_PointSize=diameter*factor;
})glsl";
constexpr auto frag = R"glsl(#version 460 core
in vec3 light;
uniform int mode;
out vec4 result;
void main(){
    vec2 d=gl_PointCoord-.5;
    float w=mode==0?1.:exp(-16.*dot(d,d));
    result=vec4(light*w,1.);
})glsl";
constexpr auto screen = R"glsl(#version 460 core
out vec2 uv;
void main(){
    uv=vec2((gl_VertexID<<1)&2,gl_VertexID&2);
    gl_Position=vec4(uv*2.-1.,0.,1.);
})glsl";
constexpr auto tonemap = R"glsl(#version 460 core
in vec2 uv;
uniform sampler2D field;
uniform float exposure;
uniform int colorMode;
uniform int mode;
out vec4 result;
void main(){
    vec3 col=textureLod(field,uv,0.).rgb;
    if(mode==0){ result=vec4(col,1); return; }
    vec3 blurred=textureLod(field,uv,3.).rgb;
    vec3 haze=textureLod(field,uv,5.).rgb;
    vec3 c=col+.40*blurred+.14*haze;
    if(colorMode==0){
        // A surface-density palette. It does not assign temperatures to particles.
        float density=blurred.g*.55+haze.g*.45;
        vec3 tint=mix(vec3(.32,.60,1.0),vec3(.66,.83,1.),smoothstep(.0,.23,density));
        tint=mix(tint,vec3(1.34,.82,.49),smoothstep(.24,1.05,density));
        c=c.g*tint;
    }
    if(mode==2){
        vec3 local=textureLod(field,uv,2.).rgb;
        c=max(vec3(0.),(local+.3*col)/(.06+haze)-.85)*.42;
    }
    vec3 rgb=pow(1.-exp(-c*exposure),vec3(.70));
    result=vec4(rgb+vec3(.008,.014,.030),1);
})glsl";
GLuint program(const char* vs, const char* fsSource)
{
    GLuint id = glCreateProgram();
    for (auto [type, src] : {std::pair{GL_VERTEX_SHADER, vs}, std::pair{GL_FRAGMENT_SHADER, fsSource}})
    {
        GLuint shader = glCreateShader(type);
        glShaderSource(shader, 1, &src, nullptr);
        glCompileShader(shader);
        GLint ok;
        glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
        if (!ok)
        {
            char log[2048];
            glGetShaderInfoLog(shader, sizeof log, nullptr, log);
            throw std::runtime_error(log);
        }
        glAttachShader(id, shader);
        glDeleteShader(shader);
    }
    glLinkProgram(id);
    GLint ok;
    glGetProgramiv(id, GL_LINK_STATUS, &ok);
    if (!ok)
    {
        char log[2048];
        glGetProgramInfoLog(id, sizeof log, nullptr, log);
        throw std::runtime_error(log);
    }
    return id;
}
struct Camera
{
    glm::vec3 center{};
    bool perspective = false, orbit = false;
    float zoom = 1, span = 22, yaw = 0, pitch = 0;
    void fit(const Scene& s)
    {
        zoom = 1;
        pitch = yaw = 0;
        center = {};
        span = 1;
        for (auto& c : s.groups)
        {
            if (c.kind == Kind::Dwarf)
                continue;
            float extra = c.radius * (c.kind == Kind::Disk ? 6 : 1.2f);
            span = std::max(span, std::max(std::abs(c.position[0]) * .84f, std::abs(c.position[1])) + extra);
        }
    }
    glm::mat4 matrix(float aspect, float offset) const
    {
        float h = span / zoom, w = h * aspect;
        auto m = glm::ortho(-w * (1 + offset), w * (1 - offset), -h, h, -10000.f, 10000.f);
        if (perspective)
        {
            auto project = glm::perspective(glm::radians(44.f), aspect, .005f, 20000.f);
            project[2][0] = -offset;
            m = glm::translate(project, glm::vec3(0, 0, -h / std::tan(glm::radians(22.f))));
        }
        return glm::translate(glm::rotate(glm::rotate(m, pitch, {1, 0, 0}), yaw, {0, 0, 1}), -center);
    }
    void input(bool flat)
    {
        auto& io = ui::GetIO();
        if (io.WantCaptureMouse)
            return;
        zoom = std::clamp(zoom * std::exp(io.MouseWheel * .13f), .01f, 2000.f);
        if (!flat && ui::IsMouseDragging(0))
        {
            yaw += io.MouseDelta.x * .006f;
            pitch += io.MouseDelta.y * .006f;
        }
        if (ui::IsMouseDragging(1) || (flat && ui::IsMouseDragging(0)))
        {
            float s = span * 2 / (io.DisplaySize.y * zoom);
            auto inv = glm::inverse(glm::rotate(glm::rotate(glm::mat4(1), pitch, {1, 0, 0}), yaw, {0, 0, 1}));
            center += glm::vec3(inv * glm::vec4(-io.MouseDelta.x * s, io.MouseDelta.y * s, 0, 0));
        }
    }
};
struct Layer
{
    GLuint vao[2]{}, buf[2]{};
    std::unique_ptr<Gpu> gpu;
    int count = 0, slot = 0;
    Scene scene;
    Stats baseline{};
    Layer(const State& state, float budget)
        : gpu(std::make_unique<Gpu>(state, false, budget)), count(int(state.pos.size())), scene(state.scene)
    {
        glGenVertexArrays(2, vao);
        glGenBuffers(2, buf);
        try
        {
            for (int i = 0; i < 2; i++)
            {
                glBindVertexArray(vao[i]);
                glBindBuffer(GL_ARRAY_BUFFER, buf[i]);
                glBufferData(GL_ARRAY_BUFFER, sizeof(Vec) * 2 * count, nullptr, GL_DYNAMIC_DRAW);
                for (int j = 0; j < 2; j++)
                {
                    glEnableVertexAttribArray(j);
                    glVertexAttribPointer(j, 4, GL_FLOAT, GL_FALSE, 2 * sizeof(Vec),
                                          reinterpret_cast<void*>(j * sizeof(Vec)));
                }
                gpu->attach(buf[i], i);
            }
            glBindVertexArray(0);
            baseline = gpu->analyze();
        }
        catch (...)
        {
            release();
            throw;
        }
    }
    void release()
    {
        gpu.reset();
        glDeleteVertexArrays(2, vao);
        glDeleteBuffers(2, buf);
    }
    ~Layer() { release(); }
};
struct Renderer
{
    GLuint particleProgram = program(vertex, frag), post = program(screen, tonemap), frame{}, texture{}, quad{};
    int mode = 1, color = 0, w = 0, h = 0;
    float size = .8f, exposure = 1.3f;
    Renderer()
    {
        glGenFramebuffers(1, &frame);
        glGenVertexArrays(1, &quad);
        glEnable(GL_PROGRAM_POINT_SIZE);
    }
    ~Renderer()
    {
        glDeleteProgram(particleProgram);
        glDeleteProgram(post);
        glDeleteTextures(1, &texture);
        glDeleteFramebuffers(1, &frame);
        glDeleteVertexArrays(1, &quad);
    }
    bool adaptive = false;
    void draw(unsigned vao, int count, glm::mat4 view, int left, int width, int height, const Frame& coords,
              bool showDark, float gradient, float boost = 1)
    {
        glBindFramebuffer(GL_FRAMEBUFFER, frame);
        if (w != width || h != height)
        {
            w = width;
            h = height;
            glDeleteTextures(1, &texture);
            glGenTextures(1, &texture);
            glBindTexture(GL_TEXTURE_2D, texture);
            glTexStorage2D(GL_TEXTURE_2D, std::min(7, 1 + int(std::log2(std::max(w, h)))), GL_RGBA32F, w, h);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
            if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
                throw std::runtime_error("Failed to allocate HDR target");
        }
        glViewport(0, 0, w, h);
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE);
        glUseProgram(particleProgram);
        glUniformMatrix4fv(glGetUniformLocation(particleProgram, "camera"), 1, GL_FALSE, glm::value_ptr(view));
        glUniform1i(glGetUniformLocation(particleProgram, "mode"), mode);
        glUniform1i(glGetUniformLocation(particleProgram, "colorMode"), color);
        float d = mode ? std::max(2.f, size * h * .0065f) : std::max(1.f, size);
        glUniform1f(glGetUniformLocation(particleProgram, "diameter"), d);
        glUniform1f(glGetUniformLocation(particleProgram, "weight"),
                    1800.f * (h / 1000.f) * (h / 1000.f) * 36 / (d * d));
        glUniform1i(glGetUniformLocation(particleProgram, "dynamicSize"), adaptive);
        glUniform1i(glGetUniformLocation(particleProgram, "hideDark"), !showDark);
        glUniform1f(glGetUniformLocation(particleProgram, "gradient"), gradient);
        glUniform3fv(glGetUniformLocation(particleProgram, "center"), 1, &coords.center.x);
        glUniform3fv(glGetUniformLocation(particleProgram, "drift"), 1, &coords.velocity.x);
        glUniform3fv(glGetUniformLocation(particleProgram, "normal"), 1, &coords.z.x);
        glm::vec3 eye = glm::normalize(glm::vec3(view[0][2], view[1][2], view[2][2]));
        glUniform3fv(glGetUniformLocation(particleProgram, "sight"), 1, glm::value_ptr(eye));
        glBindVertexArray(vao);
        glDrawArrays(GL_POINTS, 0, count);
        glDisable(GL_BLEND);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glBindTexture(GL_TEXTURE_2D, texture);
        if (mode)
            glGenerateMipmap(GL_TEXTURE_2D);
        glUseProgram(post);
        glUniform1i(glGetUniformLocation(post, "mode"), mode);
        glUniform1i(glGetUniformLocation(post, "colorMode"), color);
        glUniform1f(glGetUniformLocation(post, "exposure"), exposure * boost);
        glViewport(left, 0, width, height);
        glBindVertexArray(quad);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glBindVertexArray(0);
        glUseProgram(0);
    }
};
fs::path choose(GLFWwindow*, bool save, bool checkpoint, const wchar_t* custom = nullptr)
{
    wchar_t name[32768]{};
    OPENFILENAMEW of{sizeof(of)};
    of.hwndOwner = GetActiveWindow();
    of.lpstrFile = name;
    of.nMaxFile = 32768;
    of.lpstrFilter = L"SpiralWake scene\0*.json\0";
    if (checkpoint)
        of.lpstrFilter = save ? L"SpiralWake checkpoint\0*.swk\0" : L"SpiralWake checkpoint\0*.swk;*.stars\0";
    if (custom)
        of.lpstrFilter = custom;
    of.lpstrDefExt = checkpoint ? L"swk" : L"json";
    of.Flags = OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST | (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    return (save ? GetSaveFileNameW(&of) : GetOpenFileNameW(&of)) ? fs::path(name) : fs::path{};
}
struct History
{
    Stats latest{};
    std::vector<float> modes[12], heat, inner;
    int selected = 1;
    static void append(std::vector<float>& v, float sample)
    {
        if (v.size() == 400)
            v.erase(v.begin());
        v.push_back(sample);
    }
    void sample(Stats s)
    {
        latest = s;
        float mass = 0, dispersion = 0, strength[12]{};
        for (int i = 5; i < 27; ++i)
        {
            auto& b = s.ring[i];
            if (b.count < 8)
                continue;
            mass += b.mass;
            dispersion += b.vr2 - b.vr * b.vr / b.mass;
            for (int j = 0; j < 12; j++)
                strength[j] += std::hypot(b.cosM[j], b.sinM[j]);
        }
        for (int j = 0; j < 12; j++)
            append(modes[j], mass > 0 ? strength[j] / mass : 0);
        append(heat, mass > 0 ? kms * std::sqrt(std::max(0.f, dispersion / mass)) : 0);
        float x = 0, y = 0, m = 0;
        for (int i = 0; i < 8; i++)
        {
            const auto& b = s.ring[i];
            x += b.cosM[1];
            y += b.sinM[1];
            m += b.mass;
        }
        append(inner, m > 0 ? std::hypot(x, y) / m : 0);
    }
    void panel(const Stats& ref)
    {
        auto& s = latest;
        ui::TextColored(cyan, "Conservation since load");
        ui::Text("Energy drift       %+.5f %%",
                 100 * (s.energy - ref.energy) / std::max(1e-9f, std::abs(ref.energy)));
        ui::Text("Delta Lz            %+.5g", s.lz - ref.lz);
        ui::Text("Stellar delta Lz    %+.5g", s.diskLz - ref.diskLz);
        ui::SeparatorText("Primary component");
        ui::Combo("Mode", &selected,
                  "m = 1\0m = 2\0m = 3\0m = 4\0m = 5\0m = 6\0m = 7\0m = 8\0m = 9\0m = 10\0m = 11\0m = 12\0");
        auto& m = modes[selected];
        if (!m.empty())
        {
            ui::Text("Mean amplitude    %.3f", m.back());
            ui::PlotLines("##mode", m.data(), int(m.size()), 0, nullptr, 0, FLT_MAX, {-1, 65});
            ui::Text("Bar indicator   /   inner A2   %.3f", inner.back());
            ui::PlotLines("##bar", inner.data(), int(inner.size()), 0, nullptr, 0, FLT_MAX, {-1, 65});
            ui::Text("Radial dispersion    %.1f km/s", heat.back());
            ui::PlotLines("##heat", heat.data(), int(heat.size()), 0, nullptr, 0, FLT_MAX, {-1, 65});
        }
        float speed[bins]{}, amplitude[bins]{};
        for (int i = 0; i < bins; i++)
        {
            auto& b = s.ring[i];
            if (b.count < 8)
                continue;
            speed[i] = kms * b.vt / b.mass;
            amplitude[i] = std::hypot(b.cosM[selected], b.sinM[selected]) / b.mass;
        }
        ui::TextUnformatted("Rotation curve   /   km/s");
        ui::PlotLines("##vel", speed, bins, 0, nullptr, FLT_MAX, FLT_MAX, {-1, 65});
        ui::Text("m = %d   /   radius", selected + 1);
        ui::PlotHistogram("##ampl", amplitude, bins, 0, nullptr, 0, FLT_MAX, {-1, 65});
        ui::TextWrapped("Rings span six scale lengths. A strong m = 2 signal can come from a bar, spiral arms "
                        "or tidal distortion.");
    }
};
void theme()
{
    auto& st = ui::GetStyle();
    st.WindowPadding = {18, 16};
    st.FramePadding = {9, 6};
    st.ItemSpacing = {9, 9};
    st.WindowRounding = 12;
    st.FrameRounding = 5;
    st.GrabRounding = 4;
    st.TabRounding = 5;
    auto c = st.Colors;
    c[ImGuiCol_WindowBg] = {.044f, .069f, .102f, .96f};
    c[ImGuiCol_Text] = {.91f, .94f, .98f, 1};
    c[ImGuiCol_TextDisabled] = quiet;
    c[ImGuiCol_Border] = {.19f, .25f, .32f, .75f};
    c[ImGuiCol_FrameBg] = c[ImGuiCol_Button] = c[ImGuiCol_Tab] = {.105f, .154f, .21f, 1};
    c[ImGuiCol_FrameBgHovered] = c[ImGuiCol_ButtonHovered] = c[ImGuiCol_HeaderHovered] =
        c[ImGuiCol_TabHovered] = {.16f, .29f, .38f, 1};
    c[ImGuiCol_ButtonActive] = c[ImGuiCol_TabSelected] = c[ImGuiCol_Header] = {.1f, .34f, .4f, 1};
    c[ImGuiCol_SliderGrab] = c[ImGuiCol_CheckMark] = c[ImGuiCol_PlotLines] = cyan;
    c[ImGuiCol_PlotHistogram] = gold;
    c[ImGuiCol_Separator] = c[ImGuiCol_Border];
}
void capture(const fs::path&, GLFWwindow*);
struct App
{
    GLFWwindow* win;
    Renderer renderer;
    Camera camera;
    std::unique_ptr<Layer> layer;
    Scene draft = preset(1);
    std::future<State> loading;
    History history;
    bool playing = true, stepOnce = false, dark = false, show = true, preview = false, analysis = false,
         follow = false, dirty = false;
    int selected = 1, group = 0, speed = 1;
    std::string message;
    Clock::time_point lastStats{}, lastRate = Clock::now();
    std::uint64_t lastTick = 0, displayed = 0, sampled = 0;
    float rate = 0;
    ImFont* headline{};
    Research lab;
    std::unique_ptr<GpuLease> ownership;
    Playback replay[2];
    int alternate = 6, reverse = 0, bookmark = 0;
    float duty = 100, budget = 24, freeMemory = 0;
    bool split = false, autoDetail = true;
    fs::path layout = exeFolder() / "workspace.ini";
    fs::path queued = exeFolder() / "waiting.txt";
    void persistQueue()
    {
        std::ostringstream paths;
        for (const auto& p : queue)
            paths << p.string() << '\n';
        atomicText(queued, paths.str());
    }
    void restore()
    {
        std::ifstream config(layout);
        if (config)
        {
            config >> lab.width >> lab.open >> lab.page >> duty >> budget >> renderer.adaptive >> autoDetail;
            lab.width = std::clamp(lab.width, 330.f, 670.f);
            lab.page = std::clamp(lab.page, 0, 5);
            duty = std::clamp(duty, 1.f, 100.f);
            budget = std::clamp(budget, 1.f, 28.f);
        }
        std::ifstream waiting(queued);
        std::string path;
        while (std::getline(waiting, path))
            if (fs::is_regular_file(path))
                queue.emplace_back(path);
    }
    void persist()
    {
        std::ofstream config(layout);
        config << lab.width << ' ' << lab.open << ' ' << lab.page << ' ' << duty << ' ' << budget << ' '
               << renderer.adaptive << ' ' << autoDetail;
        persistQueue();
    }
    std::atomic<bool> pauseJob = false;
    std::atomic<float> progress = 0;
    std::future<void> background;
    std::vector<fs::path> queue;
    fs::path lastRun;
    int resolution = 1;
    Clock::time_point lastReplay{}, lastMemory{}, blockedUntil{}, started{};
    bool scheduled = false;
    bool screenshot = false;
    ~App()
    {
        pauseJob = true;
        if (background.valid())
            background.wait();
    }
    void closeReplay()
    {
        for (auto& p : replay)
            p.close();
        reverse = 0;
    }
    void acquire()
    {
        if (!ownership)
            ownership = std::make_unique<GpuLease>();
    }
    void readJob(const fs::path& file, bool resume)
    {
        if (background.valid())
            return;
        auto root = resume ? file.parent_path()
                           : exeFolder() / "results" /
                                 (file.stem().string() + "-" +
                                  std::to_string(std::chrono::system_clock::now().time_since_epoch().count()));
        lastRun = root;
        playing = false;
        stepOnce = false;
        if (layer)
            layer->gpu->wait();
        ownership.reset();
        progress = 0;
        pauseJob = false;
        auto settings = RunOptions{std::min(75.f, duty), budget, [this] { return pauseJob.load(); },
                                   [this](std::string, float f) { progress = f; }};
        background = std::async(std::launch::async,
                                [file, root, resume, settings] { campaign(file, root, resume, settings); });
    }
    explicit App(GLFWwindow* window) : win(window) {}
    void load(State state)
    {
        if (background.valid())
            throw std::runtime_error("Pause the campaign before running a new simulation.");
        acquire();
        auto bytes = Gpu::estimate(state.scene, true);
        if (bytes > budget * 1073741824.f || bytes + (4ull << 30) > Gpu::freeBytes())
            throw std::runtime_error(
                "GPU memory budget exceeded. Select a smaller profile or free GPU memory.");
        auto next = std::make_unique<Layer>(state, budget);
        if (!state.tick && state.birth.empty() && state.scene.groups[0].kind == Kind::Disk)
        {
            inspect(state, next->gpu->accelerations());
            next->gpu->remember(state.birth);
        }
        closeReplay();
        lab.reset();
        scheduled = false;
        blockedUntil = {};
        next->gpu->render(0, true);
        next->gpu->wait();
        layer = std::move(next);
        camera.fit(layer->scene);
        history = {};
        history.sample(layer->baseline);
        lastTick = displayed = sampled = state.tick;
        lastRate = Clock::now();
        rate = 0;
        message.clear();
        playing = true;
        preview = false;
        dirty = false;
        follow = false;
        stepOnce = false;
    }
    void launch(Scene s)
    {
        if (loading.valid())
            return;
        closeReplay();
        validate(s);
        preview = false;
        playing = false;
        loading = std::async(std::launch::async, prepare, std::move(s));
    }
    void tick()
    {
        if (auto now = Clock::now(); now - lastMemory > 1s)
        {
            lastMemory = now;
            freeMemory = Gpu::freeBytes() / 1073741824.f;
        }
        if (background.valid() && background.wait_for(0s) == std::future_status::ready)
        {
            background.get();
            message = "Campaign complete. Results in " + lastRun.string();
            if (!queue.empty() && !pauseJob)
            {
                auto file = queue.front();
                queue.erase(queue.begin());
                persistQueue();
                readJob(file, false);
            }
        }
        if (replay[0].index >= 0)
        {
            if (reverse && Clock::now() - lastReplay > 100ms)
            {
                lastReplay = Clock::now();
                int i = replay[0].index + reverse;
                if (i < 0 || i >= int(replay[0].files.size()))
                    reverse = 0;
                else
                    seek(i);
            }
            return;
        }
        if (loading.valid() && loading.wait_for(0s) == std::future_status::ready)
            load(loading.get());
        if (!layer)
            return;
        auto& g = *layer->gpu;
        if (!g.ready())
            return;
        auto now = Clock::now();
        if (scheduled)
        {
            scheduled = false;
            if (duty < 100)
                blockedUntil = now + std::chrono::duration_cast<Clock::duration>((now - started) *
                                                                                 ((100.f - duty) / duty));
        }
        if (!background.valid())
            lab.sampleGpu(g, lab.open || renderer.color >= 3 || (split && alternate >= 3));
        if (lab.track && !lab.trail.empty())
        {
            auto p = lab.trail.back().front();
            camera.center = {p.x, p.y, p.z};
        }
        float seconds = std::chrono::duration<float>(now - lastRate).count();
        if (seconds > .5f)
        {
            rate = float(g.tick() - lastTick) / seconds;
            lastRate = now;
            lastTick = g.tick();
        }
        if (!background.valid() && now - lastStats > ((analysis || follow) ? 180ms : 1000ms) &&
            (sampled != g.tick() || follow))
        {
            auto stats = g.analyze();
            lastStats = now;
            if (!std::isfinite(stats.energy))
            {
                playing = false;
                throw std::runtime_error("Nonfinite state. Reduce the timestep.");
            }
            if (sampled != g.tick())
            {
                history.sample(stats);
                sampled = g.tick();
            }
            if (follow)
                camera.center = {stats.center.x, stats.center.y, stats.center.z};
        }
        if (displayed != g.tick() || dirty)
        {
            int back = 1 - layer->slot;
            g.render(back, true);
            layer->slot = back;
            displayed = g.tick();
            dirty = false;
        }
        if (!playing && !stepOnce)
            ownership.reset();
        if (!preview && !loading.valid() && !background.valid() && (playing || stepOnce) && now >= blockedUntil)
        {
            acquire();
            scheduled = true;
            started = now;
            for (int i = 0; i < (stepOnce || duty < 100 ? 1 : speed); ++i)
                g.step();
            stepOnce = false;
        }
    }
    void select(int index, bool live)
    {
        selected = index;
        draft = preset(index, live);
        group = 0;
        preview = true;
        camera.fit(draft);
        renderer.mode = index == 5 ? 0 : 1;
    }
    void edit()
    {
        ui::Checkbox("Preview layout", &preview);
        if (ui::Checkbox("Planar sandbox", &draft.planar))
        {
            if (draft.planar)
            {
                draft.live = false;
                for (auto& c : draft.groups)
                    c.kind = Kind::Cluster;
            }
            camera.fit(draft);
        }
        ui::InputScalar("Seed", ImGuiDataType_U32, &draft.seed);
        if (ui::Button("+ Component") && draft.groups.size() < maxGroups)
        {
            draft.groups.push_back(draft.groups[group]);
            group = int(draft.groups.size()) - 1;
            draft.groups[group].position[0] += 10;
        }
        ui::SameLine();
        if (ui::Button("Remove") && draft.groups.size() > 1)
        {
            draft.groups.erase(draft.groups.begin() + group);
            group = 0;
        }
        ui::SliderInt("Component", &group, 0, int(draft.groups.size()) - 1);
        auto& c = draft.groups[group];
        if (!draft.planar)
        {
            int k = int(c.kind);
            if (ui::Combo("Profile", &k,
                          "Stellar disk\0Cluster\0Dark satellite\0Plummer cluster\0Central mass\0"))
                c.kind = Kind(k);
        }
        if (c.kind != Kind::Dwarf)
        {
            ui::InputInt("Stars", &c.count, 1000, 10000);
            ui::DragFloat("Mass (1e10 Msun)", &c.mass, .01f, .001f, 1000);
            ui::DragFloat("Radius (kpc)", &c.radius, .05f, .01f, 100);
        }
        if (c.kind == Kind::Disk)
        {
            ui::DragFloat("Height (kpc)", &c.height, .01f, .01f, 10);
            ui::SliderFloat("Toomre Q", &c.q, .8f, 2.5f, "%.2f");
            ui::DragFloat("Gradient (dex/kpc)", &c.gradient, .001f, -1, 1);
            ui::SliderFloat("Age (Gyr)", &c.age, 0, 14);
            if (ui::TreeNode("Additional populations"))
            {
                ui::InputInt("Thick disk", &c.thick, 1000);
                if (c.thick)
                {
                    ui::DragFloat("Thick mass", &c.thickMass, .01f, .01f, 100);
                    ui::DragFloat("Thick radius", &c.thickRadius, .05f, .1f, 100);
                    ui::DragFloat("Thick height", &c.thickHeight, .01f, .05f, 10);
                    ui::DragFloat("Thick Q", &c.thickQ, .01f, .5f, 5);
                    ui::Checkbox("Counter-rotate", &c.counter);
                }
                ui::InputInt("Bulge", &c.bulge, 1000);
                if (c.bulge)
                {
                    ui::DragFloat("Bulge mass", &c.bulgeMass, .01f, .01f, 100);
                    ui::DragFloat("Bulge scale", &c.bulgeScale, .01f, .01f, 100);
                    ui::Checkbox("Plummer bulge", &c.plummerBulge);
                }
                ui::InputInt("Stellar halo", &c.envelope, 1000);
                if (c.envelope)
                {
                    ui::DragFloat("Envelope mass", &c.envelopeMass, .01f, .01f, 100);
                    ui::DragFloat("Envelope scale", &c.envelopeScale, .1f, .1f, 100);
                }
                ui::DragFloat("Central mass", &c.central, .00001f, 0, 10, "%.6f");
                ui::TreePop();
            }
            bool flip = c.spin < 0;
            if (ui::Checkbox("Reverse rotation", &flip))
                c.spin = flip ? -1.f : 1.f;
        }
        if (c.kind == Kind::Cluster)
        {
            ui::SliderFloat("Spin", &c.spin, -3, 3);
            ui::DragFloat("Spread (km/s)", &c.dispersion, .25f, 0, 500);
        }
        else if (galaxy(c))
        {
            ui::Combo("Halo dynamics", &c.haloMode, "Inherit\0Smooth\0Live\0");
            int p = int(c.profile);
            if (ui::Combo("Density", &p, "Hernquist\0Cored Dehnen\0Truncated NFW\0"))
            {
                c.profile = Profile(p);
                if (p)
                    c.haloMode = 2;
            }
            if (p == 2)
                ui::DragFloat("Concentration", &c.concentration, .1f, 2, 60);
            ui::DragFloat("Halo (1e10 Msun)", &c.haloMass, .5f, .01f, 1000);
            ui::DragFloat("Halo scale (kpc)", &c.haloScale, .1f, .01f, 300);
            if (responsive(c, draft.live))
            {
                ui::InputInt("Dark matter", &c.dark, 10000, 100000);
                if (c.kind == Kind::Disk && c.dark > 0 && c.haloMass * c.count > 10 * c.mass * c.dark)
                    ui::TextColored(gold, "Heavy halo particles may heat disk");
            }
        }
        ui::TextUnformatted("Position (kpc)");
        ui::SetNextItemWidth(-1);
        ui::DragFloat3("##pos", c.position.data(), .1f, 0, 0, "%.2f");
        ui::TextUnformatted("Velocity (km/s)");
        ui::SetNextItemWidth(-1);
        ui::DragFloat3("##vel", c.velocity.data(), 1, 0, 0, "%.1f");
        if (!draft.planar)
        {
            ui::SliderFloat("Tilt", &c.tilt, -180, 180, "%.0f deg");
            ui::SliderFloat("Azimuth", &c.azimuth, -180, 180, "%.0f deg");
        }
        if (group > 0 && ui::TreeNode("Encounter orbit"))
        {
            static float separation = 60, peri = 12, excess = 100, inclination = 0;
            ui::DragFloat("Separation", &separation, .1f, 1, 500);
            ui::DragFloat("Pericenter", &peri, .1f, 0, 500);
            ui::DragFloat("Signed excess", &excess, 1, -400, 600);
            ui::TextWrapped("Negative for bound, zero for parabolic, positive for hyperbolic. Approximate "
                            "spherical orbit.");
            ui::SliderFloat("Inclination", &inclination, 0, 180);
            if (ui::Button("Apply orbit"))
                try
                {
                    encounter(c, draft.groups[0], separation, peri, excess, inclination);
                }
                catch (std::exception& e)
                {
                    message = e.what();
                }
            ui::TreePop();
        }
        ui::SeparatorText("Integration");
        int solver = int(draft.solver);
        if (ui::Combo("Gravity", &solver, "Auto\0Direct\0Tree\0Cooperative tree\0"))
            draft.solver = Solver(solver);
        ui::DragFloat("Step (Myr)", &draft.dt, .001f, .001f, 5);
        ui::DragFloat("Softening (kpc)", &draft.epsilon, .001f, .001f, 5);
        ui::SliderFloat("Opening angle", &draft.theta, .1f, .8f);
        ui::DragFloat("Dark softening", &draft.darkEpsilon, .001f, 0, 5);
        ui::SliderInt("Block levels", &draft.levels, 0, 4);
        if (draft.levels)
            ui::TextColored(gold, "Experimental subcycling");
        ui::Checkbox("Compensated updates", &draft.compensated);
        ui::Checkbox("Adaptive opening", &draft.adaptiveOpening);
        ui::Checkbox("CUDA graphs", &draft.graphs);
        ui::SliderInt("Traversal batch", &draft.batch, 32, 2048);
        ui::DragFloat("Perturbation (kpc)", &draft.perturb, .000001f, 0, 1, "%.7f");
        try
        {
            ui::Text("Estimated GPU load   %.2f GiB", Gpu::estimate(draft, true) / 1073741824.f);
        }
        catch (std::exception& e)
        {
            ui::TextWrapped("%s", e.what());
        }
    }
    static constexpr const char* colors =
        "Density\0Speed\0Component\0Birth radius\0Radius\0Line of sight\0Radial flow\0Vertical flow\0Angular "
        "momentum change\0Guiding radius change\0Local dispersion\0Stellar residual\0Halo density\0Halo "
        "residual\0Metallicity\0Potential\0Acceleration\0Halo in disk frame\0";
    void seek(int i)
    {
        replay[0].seek(i);
        if (replay[1].index >= 0)
        {
            replay[1].seek(std::min(i, int(replay[1].files.size()) - 1));
            if (std::abs(replay[1].frame.time - replay[0].frame.time) > .001f)
            {
                replay[1].close();
                reverse = 0;
                throw std::runtime_error("Playback timelines differ in physical time");
            }
        }
    }
    void recordings()
    {
        for (int i = 0; i < 2; ++i)
        {
            if (i && !replay[0].vao)
                break;
            if (ui::Button(i ? "Pair second run" : "Open replay", {-1, 0}))
            {
                auto p = choose(win, false, false, L"Recorded frames\0*.swr\0");
                if (!p.empty())
                    try
                    {
                        playing = false;
                        stepOnce = false;
                        ownership.reset();
                        if (!i)
                            closeReplay();
                        replay[i].open(p);
                        if (renderer.color >= 3)
                            renderer.color = 0;
                        if (alternate >= 3)
                            alternate = renderer.color;
                        if (i)
                        {
                            if (replay[0].files.size() != replay[1].files.size())
                            {
                                replay[1].close();
                                throw std::runtime_error("Choose two runs with matching playback cadence");
                            }
                            seek(replay[0].index);
                            split = true;
                        }
                        preview = false;
                        lab.open = false;
                    }
                    catch (std::exception& e)
                    {
                        message = e.what();
                    }
            }
        }
        if (replay[0].index < 0)
            return;
        ui::Text("Replay   %.1f Myr", replay[0].frame.time);
        int i = replay[0].index;
        if (ui::SliderInt("Frame", &i, 0, int(replay[0].files.size()) - 1))
            try
            {
                seek(i);
            }
            catch (std::exception& e)
            {
                message = e.what();
            }
        if (ui::Button("Reverse"))
            reverse = -1;
        ui::SameLine();
        if (ui::Button("Stop"))
            reverse = 0;
        ui::SameLine();
        if (ui::Button("Forward"))
            reverse = 1;
        if (ui::Button("Bookmark"))
            bookmark = i;
        ui::SameLine();
        if (ui::Button("Go to marker"))
            try
            {
                seek(std::min(bookmark, int(replay[0].files.size()) - 1));
            }
            catch (std::exception& e)
            {
                message = e.what();
            }
        if (ui::Button("Return to simulation"))
        {
            closeReplay();
            split = false;
        }
        ui::TextWrapped("Reduced replay. Resume an exact .swk file to branch the simulation.");
    }
    void jobs()
    {
        static fs::path path;
        static Schedule info;
        if (ui::Button("Choose campaign", {-1, 0}))
        {
            auto p = choose(win, false, false);
            if (!p.empty())
                try
                {
                    info = estimateCampaign(p);
                    path = p;
                }
                catch (std::exception& e)
                {
                    message = e.what();
                }
        }
        if (!path.empty())
        {
            ui::TextWrapped("%s", path.filename().string().c_str());
            ui::Text("%d runs    %.2f GiB disk", info.cases, info.bytes / 1073741824.f);
            ui::Text("%.2f GiB GPU estimate", info.maxMemory);
            if (ui::Button("Add to queue"))
            {
                queue.push_back(path);
                persistQueue();
            }
        }
        ui::Text("%zu waiting", queue.size());
        for (auto& p : queue)
            ui::BulletText("%s", p.filename().string().c_str());
        if (!queue.empty() && ui::Button("Clear waiting"))
        {
            queue.clear();
            persistQueue();
        }
        if (background.valid())
        {
            ui::ProgressBar(progress, {-1, 0});
            if (ui::Button("Pause campaign"))
                pauseJob = true;
        }
        else
        {
            if (!queue.empty() && ui::Button("Start queue", {-1, 0}))
            {
                auto p = queue.front();
                queue.erase(queue.begin());
                persistQueue();
                readJob(p, false);
            }
            if (ui::Button("Resume campaign", {-1, 0}))
            {
                auto p = choose(win, false, false, L"Saved campaign\0campaign.json\0");
                if (!p.empty())
                    readJob(p, true);
            }
        }
        if (!lastRun.empty())
            ui::TextWrapped("%s", lastRun.string().c_str());
        ui::TextWrapped("Choose a definition from experiments. Resume with the saved campaign.json. Pausing "
                        "preserves the last completed checkpoint.");
    }
    void view()
    {
        ui::Combo("Display", &renderer.mode, "Points\0Luminous\0Contrast\0");
        const char* choices = replay[0].index >= 0 ? "Density\0Speed\0Component\0" : colors;
        ui::Combo("Color", &renderer.color, choices);
        ui::Checkbox("Side by side", &split);
        if (split)
            ui::Combo("Right color", &alternate, choices);
        ui::Checkbox("Adaptive splats", &renderer.adaptive);
        ui::Checkbox("Perspective", &camera.perspective);
        ui::SameLine();
        ui::Checkbox("Orbit", &camera.orbit);
        ui::SliderFloat("Size", &renderer.size, .3f, 4, "%.2f");
        ui::SliderFloat("Exposure", &renderer.exposure, .01f, 15, "%.2f", ImGuiSliderFlags_Logarithmic);
        if (ui::Checkbox("Draw dark matter", &dark))
            dirty = true;
        ui::Checkbox("Track center of mass", &follow);
        if (ui::Button("Face-on"))
            camera.yaw = camera.pitch = 0;
        ui::SameLine();
        if (ui::Button("Edge-on"))
            camera.pitch = 1.5707963f;
        ui::SameLine();
        if (ui::Button("Fit"))
            camera.fit(layer ? layer->scene : draft);
        ui::TextColored(quiet, "Left drag   Orbit      Right drag   Pan");
        ui::TextColored(quiet, "Scroll   Zoom      H   Hide controls");
        ui::TextColored(quiet, "Space   Pause      F   Fit      N   Step");
        ui::TextColored(quiet, "F11   Fullscreen     F12   Screenshot");
        ui::SeparatorText("GPU sharing");
        ui::SliderFloat("Duty", &duty, 1, 100, "%.0f%%");
        ui::SliderFloat("Budget", &budget, 1, 28, "%.0f GiB");
        if (lastMemory != Clock::time_point{})
            ui::Text("Free VRAM    %.1f GiB", freeMemory);
        if (layer && layer->baseline.energy != 0)
        {
            float drift = std::abs((history.latest.energy - layer->baseline.energy) / layer->baseline.energy);
            ui::TextColored(drift > .001f ? gold : quiet, "Energy drift    %.5f%%", 100 * drift);
        }
        ui::Checkbox("Reduce detail while orbiting", &autoDetail);
        ui::SliderFloat("Panel width", &lab.width, 330, 670, "%.0f px");
    }
    void panel(float width)
    {
        auto display = ui::GetIO().DisplaySize;
        ui::SetNextWindowPos({16, 16});
        ui::SetNextWindowSize({width, display.y - 32});
        ui::Begin("SpiralWake", nullptr,
                  ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                      ImGuiWindowFlags_NoSavedSettings);
        ui::PushFont(headline);
        ui::TextColored(cyan, "SPIRALWAKE");
        ui::PopFont();
        ui::SameLine();
        ui::TextColored(quiet, " /  GALAXY LAB   2.0");
        if (ui::Button(lab.open ? "Close research workspace" : "Research workspace     R", {-1, 30}))
            lab.open = !lab.open;
        if (layer)
        {
            ui::TextUnformatted(layer->scene.name.c_str());
            ui::TextColored(quiet, "%s   /   %d bodies",
                            layer->gpu->solver() == Solver::Direct ? "CUDA direct" : "CUDA tree", layer->count);
            ui::Text("%.2f Myr", displayed * layer->scene.dt);
            ui::SameLine();
            ui::TextColored(quiet, "  %.1f steps/s    %.0f fps", rate, ui::GetIO().Framerate);
        }
        if (loading.valid())
        {
            ui::TextColored(gold, "Preparing equilibrium model...");
            ui::TextWrapped(
                "New models are computed on the CPU and cached. Large disks may take several minutes.");
        }
        if (!message.empty())
        {
            ui::PushStyleColor(ImGuiCol_Text, gold);
            ui::TextWrapped("%s", message.c_str());
            ui::PopStyleColor();
            if (ui::SmallButton("Dismiss"))
                message.clear();
        }
        ui::BeginDisabled(!layer || loading.valid() || preview || background.valid() || replay[0].index >= 0);
        if (ui::Button(playing ? "Pause" : "Play", {86, 0}))
            playing = !playing;
        ui::SameLine();
        if (ui::Button("Step"))
        {
            stepOnce = true;
            playing = false;
        }
        ui::SameLine();
        if (ui::Button("Reset"))
            launch(layer->scene);
        ui::SliderInt("Steps / frame", &speed, 1, 16);
        ui::EndDisabled();
        ui::SeparatorText("Experiment");
        ui::BeginDisabled(loading.valid() || background.valid());
        ui::SetNextItemWidth(-1);
        if (ui::BeginCombo("##preset", draft.name.c_str()))
        {
            for (int i = 0; i < int(std::size(presets)); i++)
                if (ui::Selectable(presets[i], selected == i))
                    select(i, draft.live);
            ui::EndCombo();
        }
        if (!draft.planar &&
            std::ranges::any_of(draft.groups, [](const auto& c) { return c.kind != Kind::Cluster; }))
        {
            if (ui::Checkbox("Live dark matter", &draft.live))
            {
                for (auto& c : draft.groups)
                    if (c.kind == Kind::Disk)
                    {
                        c.count = draft.live ? 1000000 : 150000;
                        c.dark = 4 * c.count;
                    }
                    else if (c.kind == Kind::Dwarf)
                        c.dark = draft.live ? 164000 : 0;
            }
        }
        if (!draft.planar &&
            ui::Combo("Profile", &resolution, "Preview\0Interactive\0Detailed\0Live\0Research\0Extreme\0"))
        {
            setProfile(draft, resolution);
            preview = true;
        }
        ui::PushStyleColor(ImGuiCol_Button, ImVec4(.09f, .35f, .39f, 1));
        bool run = ui::Button("Run experiment", {-1, 34});
        ui::PopStyleColor();
        if (run)
            try
            {
                launch(draft);
            }
            catch (const std::exception& e)
            {
                message = e.what();
            }
        ui::EndDisabled();
        analysis = false;
        if (ui::BeginTabBar("panels"))
        {
            if (ui::BeginTabItem("View"))
            {
                view();
                ui::EndTabItem();
            }
            if (ui::BeginTabItem("Setup"))
            {
                edit();
                ui::EndTabItem();
            }
            if (ui::BeginTabItem("Analysis"))
            {
                analysis = true;
                if (layer)
                    history.panel(layer->baseline);
                ui::EndTabItem();
            }
            if (ui::BeginTabItem("Queue"))
            {
                try
                {
                    jobs();
                }
                catch (std::exception& e)
                {
                    message = e.what();
                }
                ui::EndTabItem();
            }
            if (ui::BeginTabItem("Files"))
            {
                recordings();
                ui::BeginDisabled(loading.valid() || background.valid());
                try
                {
                    if (ui::Button("Save setup", {-1, 0}))
                    {
                        auto path = choose(win, true, false);
                        if (!path.empty())
                            saveScene(draft, path);
                    }
                    if (ui::Button("Open setup", {-1, 0}))
                    {
                        auto path = choose(win, false, false);
                        if (!path.empty())
                        {
                            draft = readScene(path);
                            group = 0;
                            selected = -1;
                            preview = true;
                            camera.fit(draft);
                        }
                    }
                    if (layer && ui::Button("Save checkpoint", {-1, 0}))
                    {
                        auto path = choose(win, true, true);
                        if (!path.empty())
                            saveState(layer->gpu->snapshot(), path);
                    }
                    if (ui::Button("Resume checkpoint", {-1, 0}))
                    {
                        auto path = choose(win, false, true);
                        if (!path.empty())
                        {
                            load(readState(path));
                            draft = layer->scene;
                            group = 0;
                            selected = -1;
                            playing = false;
                        }
                    }
                }
                catch (const std::exception& e)
                {
                    message = e.what();
                }
                ui::EndDisabled();
                ui::EndTabItem();
            }
            ui::EndTabBar();
        }
        ui::End();
    }

    void overlay(glm::mat4 cameraMatrix)
    {
        auto* list = ui::GetBackgroundDrawList();
        auto d = ui::GetIO().DisplaySize;
        auto project = [&](glm::vec3 v) {
            auto p = cameraMatrix * glm::vec4(v, 1);
            return ImVec2((p.x + 1) * .5f * d.x, (1 - p.y) * .5f * d.y);
        };
        for (int i = 0; i < int(draft.groups.size()); i++)
        {
            auto& c = draft.groups[i];
            auto x = glm::make_vec3(c.position.data()), v = glm::make_vec3(c.velocity.data());
            auto start = project(x), end = project(x + v * .04f);
            auto col = i == group ? IM_COL32(92, 218, 239, 245) : IM_COL32(254, 191, 124, 215);
            float r = c.kind == Kind::Dwarf ? c.haloScale : c.radius;
            list->AddCircle(start, r * d.y * .5f * camera.zoom / camera.span, col, 72, 1.5f);
            list->AddCircleFilled(start, 3, col);
            list->AddLine(start, end, col, 2);
            float a = std::atan2(end.y - start.y, end.x - start.x);
            if (std::hypot(end.y - start.y, end.x - start.x) > 8)
                for (float t : {a + .4f, a - .4f})
                    list->AddLine(end, {end.x - 8 * std::cos(t), end.y - 8 * std::sin(t)}, col, 2);
            list->AddText({start.x + 8, start.y + 8}, col, std::format("#{}", i + 1).c_str());
        }
        list->AddText({d.x - 172, 22}, IM_COL32(92, 218, 239, 255), "LAYOUT PREVIEW");
    }
    void frame()
    {
        int w, h;
        glfwGetFramebufferSize(win, &w, &h);
        if (!w || !h)
        {
            glfwWaitEventsTimeout(.1);
            return;
        }
        try
        {
            tick();
        }
        catch (const std::exception& e)
        {
            message = e.what();
            playing = false;
            show = true;
        }
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ui::NewFrame();
        auto& io = ui::GetIO();
        if (!io.WantTextInput)
        {
            if (ui::IsKeyPressed(ImGuiKey_R, false))
                lab.open = !lab.open;
            if (ui::IsKeyPressed(ImGuiKey_F12, false))
                screenshot = true;
            if (ui::IsKeyPressed(ImGuiKey_F11, false))
            {
                static int left = 80, top = 50, oldW = 1440, oldH = 940;
                if (glfwGetWindowMonitor(win))
                    glfwSetWindowMonitor(win, nullptr, left, top, oldW, oldH, 0);
                else
                {
                    glfwGetWindowPos(win, &left, &top);
                    glfwGetWindowSize(win, &oldW, &oldH);
                    auto* monitor = glfwGetPrimaryMonitor();
                    auto* mode = glfwGetVideoMode(monitor);
                    glfwSetWindowMonitor(win, monitor, 0, 0, mode->width, mode->height, mode->refreshRate);
                }
            }
            if (ui::IsKeyPressed(ImGuiKey_H, false))
                show = !show;
            if (ui::IsKeyPressed(ImGuiKey_Space, false))
                playing = !playing;
            if (ui::IsKeyPressed(ImGuiKey_N, false))
            {
                playing = false;
                stepOnce = true;
            }
            if (ui::IsKeyPressed(ImGuiKey_F, false))
                camera.fit(layer && !preview ? layer->scene : draft);
            if (ui::IsKeyPressed(ImGuiKey_Escape, false))
                show = true;
        }
        auto width = std::min(365.f, io.DisplaySize.x * (lab.open ? .40f : .48f));
        if (show)
            panel(width);
        bool replaying = replay[0].index >= 0;
        bool work = show && lab.open && layer && !preview && !replaying;
        float right = work ? std::min(lab.width, io.DisplaySize.x * .42f) : 0.f;
        if (work)
        {
            ui::SetNextWindowPos({io.DisplaySize.x - right - 12, 16});
            ui::SetNextWindowSize({right, io.DisplaySize.y - 32});
            ui::Begin("Research", nullptr,
                      ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize);
            lab.plots(layer->scene);
            ui::End();
        }
        camera.input(layer && !preview ? layer->scene.planar : draft.planar);
        if (camera.orbit)
            camera.yaw += io.DeltaTime * .18f;
        int left = show ? int(width + 20) : 0;
        int viewWidth = std::max(1, (w - left - (work ? int(right) + 16 : 0)) / (split ? 2 : 1));
        auto matrix = camera.matrix(float(viewWidth) / h, 0);
        glViewport(0, 0, w, h);
        glClearColor(.008f, .014f, .030f, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        if ((layer && !preview) || replaying)
        {
            int color = renderer.color, mode = renderer.mode;
            if (autoDetail && io.Framerate < 30 && !io.WantCaptureMouse &&
                (ui::IsMouseDragging(0) || ui::IsMouseDragging(1)))
                renderer.mode = 0;
            for (int i = 0; i <= (split ? 1 : 0); i++)
            {
                int start = left + i * viewWidth;
                renderer.color = i ? alternate : color;
                if (replaying)
                {
                    auto& rec = replay[replay[i].index >= 0 ? i : 0];
                    if (renderer.color >= 3)
                        renderer.color = 0;
                    renderer.draw(rec.vao, int(rec.frame.tracks.size()), matrix, start, viewWidth, h, Frame{},
                                  dark, 0, 4);
                    if (show)
                        ui::GetBackgroundDrawList()->AddText(
                            {float(start + 15), 20}, IM_COL32_WHITE,
                            std::format("{}    {:.1f} Myr", rec.files.front().parent_path().filename().string(),
                                        rec.frame.time)
                                .c_str());
                }
                else
                {
                    auto vao = layer->vao[layer->slot];
                    lab.bind(vao);
                    if (lab.data.extra.empty() && renderer.color >= 3)
                        renderer.color = 0;
                    renderer.draw(vao, layer->count, matrix, start, viewWidth, h, lab.data.s.frame, dark,
                                  layer->scene.groups.front().gradient);
                    if (work)
                        lab.overlay(matrix, float(start), float(viewWidth), float(h));
                }
                if (show)
                    legend(renderer.color, float(start + 18), float(h), 2 * camera.span / (camera.zoom * h),
                           camera.perspective);
            }
            renderer.color = color;
            renderer.mode = mode;
        }
        else
        {
            glClearColor(.008f, .014f, .030f, 1);
            glClear(GL_COLOR_BUFFER_BIT);
            overlay(camera.matrix(float(w) / h, show ? (width + 20) / io.DisplaySize.x : 0));
        }
        ui::Render();
        ImGui_ImplOpenGL3_RenderDrawData(ui::GetDrawData());
        if (screenshot)
        {
            screenshot = false;
            capture(exeFolder() / std::format("SpiralWake-{}.bmp", GetTickCount64()), win);
        }
    }
};
void capture(const fs::path& path, GLFWwindow* win)
{
    int w, h;
    glfwGetFramebufferSize(win, &w, &h);
    BITMAPINFOHEADER info{};
    info.biSize = sizeof(info);
    info.biWidth = w;
    info.biHeight = h;
    info.biPlanes = 1;
    info.biBitCount = 32;
    info.biSizeImage = w * h * 4;
    BITMAPFILEHEADER file{};
    file.bfType = 0x4d42;
    file.bfOffBits = sizeof(info) + sizeof(file);
    file.bfSize = file.bfOffBits + info.biSizeImage;
    std::vector<char> pixels(info.biSizeImage);
    glReadPixels(0, 0, w, h, GL_BGRA, GL_UNSIGNED_BYTE, pixels.data());
    std::ofstream out(path, std::ios::binary);
    out.exceptions(std::ios::badbit | std::ios::failbit);
    out.write(reinterpret_cast<char*>(&file), sizeof file);
    out.write(reinterpret_cast<char*>(&info), sizeof info);
    out.write(pixels.data(), pixels.size());
}
void verify(App& app, int argc, wchar_t** argv)
{
    const auto dir = exeFolder();
    std::ofstream report(dir / "render.log");
    if (std::wstring(argv[1]) == L"--review" && argc >= 5)
    {
        app.playing = false;
        app.split = true;
        app.replay[0].open(argv[2]);
        app.replay[1].open(argv[3]);
        app.alternate = 0;
        app.seek(app.replay[0].index);
        app.frame();
        app.frame();
        glFinish();
        capture(argv[4], app.win);
        report << "Compared recorded runs at " << app.replay[0].frame.time << " Myr\n";
    }
    else if (argc >= 5)
    {
        int steps = std::stoi(argv[3]);
        if (steps < 0)
            throw std::invalid_argument("Negative step count");
        if (fs::exists(argv[2]))
        {
            app.load(readState(argv[2]));
            app.draft = app.layer->scene;
        }
        else
        {
            app.select(std::stoi(argv[2]), false);
            app.load(prepare(app.draft));
        }
        if (argc > 5 && std::wstring(argv[5]) == L"lab")
        {
            app.lab.open = true;
            app.lab.page = argc > 7 ? std::stoi(argv[7]) : 0;
            if (argc > 8)
                app.renderer.color = std::clamp(std::stoi(argv[8]), 0, 17);
        }
        bool movie = std::wstring(argv[1]) == L"--sequence";
        app.playing = false;
        app.show = argc > 5 && !movie;
        app.camera.zoom = .85f;
        for (int j = 0; j < steps; j++)
        {
            app.layer->gpu->step();
            if (movie && j % 4 == 0)
            {
                app.layer->gpu->wait();
                app.frame();
                capture(fs::path(argv[4]) / std::format("{:06}.bmp", j / 4), app.win);
            }
            if (j % 16 == 0)
                app.layer->gpu->wait();
        }
        app.layer->gpu->wait();
        app.frame();
        app.frame();
        glFinish();
        if (app.lab.open)
        {
            if (app.lab.pending.valid())
                app.lab.pending.wait();
            app.frame();
            app.frame();
        }
        if (argc > 6 && std::wstring(argv[6]) != L"-")
            saveState(app.layer->gpu->snapshot(), argv[6]);
        if (!app.message.empty())
            throw std::runtime_error(app.message);
        if (!movie)
            capture(argv[4], app.win);
        report << "Captured " << steps << " steps\n";
    }
    else
    {
        app.select(1, false);
        app.load(prepare(app.draft));
        app.playing = false;
        app.frame();
        app.frame();
        glFinish();
        capture(dir / "screen.bmp", app.win);
        auto c = preset(6);
        app.show = false;
        report << "OpenGL " << glGetString(GL_RENDERER) << "\n";
        for (int n : {5000, 100000, 1000000, 3000000, 5000000, 16000000, 250000})
        {
            c.groups[0].count = n;
            app.load(prepare(c));
            app.playing = false;
            app.frame();
            glFinish();
            auto begin = Clock::now();
            for (int i = 0; i < 12; i++)
            {
                app.frame();
                glFinish();
            }
            report << n << ", luminous ms/frame "
                   << std::chrono::duration<float, std::milli>(Clock::now() - begin).count() / 12 << std::endl;
        }
        for (int mode : {0, 1, 2})
        {
            app.renderer.mode = mode;
            app.frame();
            glFinish();
            auto start = Clock::now();
            for (int i = 0; i < 60; i++)
            {
                app.frame();
                glFinish();
            }
            report << "250000, mode " << mode << ", ms/frame "
                   << std::chrono::duration<float, std::milli>(Clock::now() - start).count() / 60 << std::endl;
        }
        app.renderer.mode = 1;
        app.playing = true;
        auto start = Clock::now();
        for (int i = 0; i < 240; i++)
        {
            app.frame();
            glFinish();
            glfwPollEvents();
        }
        float elapsed = std::chrono::duration<float>(Clock::now() - start).count();
        report << "Concurrent fps " << 240 / elapsed << ", steps/s " << app.displayed / elapsed << std::endl;
        if (!app.message.empty() || !app.displayed)
            throw std::runtime_error("Interop test failed: " + app.message);
    }
    if (glGetError() != GL_NO_ERROR)
        throw std::runtime_error("OpenGL error");
}
} // namespace
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
    bool automated =
        __argc > 1 && (std::wstring(__wargv[1]) == L"--smoke" || std::wstring(__wargv[1]) == L"--capture" ||
                       std::wstring(__wargv[1]) == L"--sequence" || std::wstring(__wargv[1]) == L"--review");
    try
    {
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        if (!glfwInit())
            throw std::runtime_error("GLFW initialization failed");
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 6);
        glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
        if (automated)
            glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
        auto* win =
            glfwCreateWindow(automated ? 1920 : 1440, automated ? 1080 : 940, "SpiralWake", nullptr, nullptr);
        if (!win)
            throw std::runtime_error("OpenGL 4.6 context unavailable");
        glfwSetWindowSizeLimits(win, 800, 560, GLFW_DONT_CARE, GLFW_DONT_CARE);
        glfwMakeContextCurrent(win);
        glfwSwapInterval(automated ? 0 : 1);
        glewExperimental = true;
        if (glewInit() != GLEW_OK)
            throw std::runtime_error("GLEW initialization failed");
        glGetError();
        selectGlDevice();
        IMGUI_CHECKVERSION();
        ui::CreateContext();
        ImPlot::CreateContext();
        auto& io = ui::GetIO();
        io.IniFilename = nullptr;
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        const char *normal = "C:/Windows/Fonts/segoeui.ttf", *bold = "C:/Windows/Fonts/seguisb.ttf";
        if (fs::exists(normal))
            io.Fonts->AddFontFromFileTTF(normal, 17);
        auto headline = fs::exists(bold) ? io.Fonts->AddFontFromFileTTF(bold, 27) : nullptr;
        theme();
        ImGui_ImplGlfw_InitForOpenGL(win, true);
        ImGui_ImplOpenGL3_Init("#version 460 core");
        {
            App app(win);
            app.headline = headline;
            if (automated)
            {
                if (std::wstring(__wargv[1]) != L"--smoke" && __argc < 5)
                    throw std::runtime_error("Capture requires preset, steps and output");
                if (std::wstring(__wargv[1]) == L"--sequence")
                    fs::create_directories(__wargv[4]);
                verify(app, __argc, __wargv);
            }
            else
            {
                app.restore();
                if (__argc > 1)
                {
                    app.load(readState(__wargv[1]));
                    app.draft = app.layer->scene;
                    app.selected = -1;
                    app.playing = false;
                }
                else
                    app.launch(app.draft);
                while (!glfwWindowShouldClose(win))
                {
                    glfwPollEvents();
                    app.frame();
                    glfwSwapBuffers(win);
                }
                app.persist();
            }
        }
        ImGui_ImplOpenGL3_Shutdown();
        ImGui_ImplGlfw_Shutdown();
        ImPlot::DestroyContext();
        ui::DestroyContext();
        glfwDestroyWindow(win);
        glfwTerminate();
        return 0;
    }
    catch (const std::exception& e)
    {
        std::ofstream(exeFolder() / "error.log") << e.what();
        if (!automated)
            MessageBoxA(nullptr, e.what(), "SpiralWake", MB_OK | MB_ICONERROR);
        return 1;
    }
}
