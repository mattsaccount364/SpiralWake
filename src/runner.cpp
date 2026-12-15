#include "lab.hpp"
#include <iostream>
#include <windows.h>
#include <atomic>
using namespace spiralwake;
namespace
{
std::atomic<bool> cancel = false;
BOOL WINAPI stop(DWORD)
{
    cancel = true;
    return TRUE;
}
} // namespace
int wmain(int argc, wchar_t** argv)
try
{
    if (argc < 3)
    {
        std::cout << "SpiralWakeRunner plan <campaign.json> | run <scene.json> <folder> | sweep "
                     "<campaign.json> <folder> | resume <folder> | analyze <folder> | compare <folder> "
                     "<folder>\nOptional --duty 50 --vram 24\n";
        return 2;
    }
    std::wstring command = argv[1];
    fs::path input = argv[2];
    if (command == L"plan")
    {
        auto info = estimateCampaign(input);
        std::cout << info.cases << " jobs, " << info.bytes / 1048576 << " MiB storage estimate, "
                  << info.maxMemory << " GiB GPU estimate\n";
        return 0;
    }
    if (command == L"analyze")
    {
        report({input});
        return 0;
    }
    if (command == L"compare" && argc == 4)
    {
        report({input, argv[3]});
        return 0;
    }
    bool resume = command == L"resume";
    if (!resume && argc < 4)
        throw std::invalid_argument("Output folder required");
    fs::path root = resume ? input : argv[3];
    RunOptions settings;
    for (int i = resume ? 3 : 4; i < argc; i += 2)
    {
        if (i + 1 >= argc)
            throw std::invalid_argument("Missing option value");
        if (std::wstring(argv[i]) == L"--duty")
            settings.duty = std::stof(argv[i + 1]);
        else if (std::wstring(argv[i]) == L"--vram")
            settings.budget = std::stof(argv[i + 1]);
        else
            throw std::invalid_argument("Unknown option");
    }
    SetConsoleCtrlHandler(stop, TRUE);
    settings.cancel = [&] { return cancel.load() || fs::exists(root / "pause"); };
    settings.progress = [](std::string name, float fraction) {
        std::cout << name << " " << fraction * 100 << "%\n" << std::flush;
    };
    if (command == L"run")
        runSingle(input, root, settings);
    else if (resume || command == L"sweep")
        campaign(resume ? root / "campaign.json" : input, root, resume, settings);
    else
        throw std::invalid_argument("Unknown command");
    return 0;
}
catch (const std::exception& e)
{
    std::cerr << e.what() << '\n';
    return 1;
}
