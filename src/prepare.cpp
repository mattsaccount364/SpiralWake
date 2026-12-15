#include "spiralwake.hpp"
#include <windows.h>
#include <format>
#include <stdexcept>
namespace spiralwake
{
fs::path exeFolder()
{
    wchar_t path[32768]{};
    GetModuleFileNameW(nullptr, path, 32768);
    return fs::path(path).parent_path();
}
State prepare(const Scene& s)
{
    auto cache = exeFolder() / "cache";
    validate(s);
    fs::create_directories(cache);
    bool missing = false;
    for (unsigned i = 0; i < s.groups.size(); ++i)
    {
        auto& c = s.groups[i];
        unsigned seed = s.seed + i * 7919u;
        if (!galaxy(c) || (!responsive(c, s.live) && c.kind == Kind::Dwarf))
            continue;
        missing |= !fs::exists(cache / modelKey(c, responsive(c, s.live), seed ? seed : 1));
    }
    if (missing)
    {
        auto file = cache / std::format("model-{}.json", GetCurrentProcessId());
        saveScene(s, file);
        auto exe = exeFolder() / "SpiralWakeInitialConditions.exe";
        std::wstring cmd = std::format(L"\"{}\" \"{}\" \"{}\"", exe.wstring(), file.wstring(), cache.wstring());
        STARTUPINFOW si{sizeof(si)};
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                            nullptr, &si, &pi))
            throw std::runtime_error("Cannot launch SpiralWakeInitialConditions.exe");
        WaitForSingleObject(pi.hProcess, INFINITE);
        DWORD code;
        GetExitCodeProcess(pi.hProcess, &code);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        fs::remove(file);
        if (code)
            throw std::runtime_error("AGAMA could not prepare this model. Check the parameters or run "
                                     "SpiralWakeInitialConditions for details.");
    }
    return generate(s, cache);
}

} // namespace spiralwake
