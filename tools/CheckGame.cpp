// Runs the mod's patch planner against a game executable, without starting the game.

#include <PatchPlanner.h>

#include <cstring>
#include <filesystem>
#include <print>

int wmain(const int p_ArgCount, const wchar_t* const* p_Args) {
    const bool s_List = p_ArgCount == 3 && wcscmp(p_Args[2], L"--list") == 0;

    if (p_ArgCount != 2 && !s_List) {
        std::println("Usage: CheckGame <path to HITMAN3.exe> [--list]");
        return 2;
    }

    const auto s_Plan = PatchPlanner::CreatePlan(p_Args[1]);

    if (!s_Plan) {
        std::println("NOT SUPPORTED: {}.", s_Plan.error());
        std::println("See docs/UPDATING.md for how to update the mod.");
        return 1;
    }

    const auto& s_Layout = s_Plan->TableLayout;

    std::println("SUPPORTED: {} places to patch.", s_Plan->Sites.size());
    std::println("  Capacity:            {}", s_Layout.Capacity);
    std::println("  Count offset:        {:#x}", s_Layout.CountOffset);
    std::println("  Load table size:     {:#x}", s_Layout.LoadTableSize);
    std::println("  Save table size:     {:#x}", s_Layout.SaveTableSize);
    std::println("  SerializeReferences: {:#x}", s_Plan->Serialize.Rva);
    std::println("  Places by value:");

    for (const auto& [s_Value, s_Count] : PatchPlanner::CountByValue(*s_Plan))
        std::println("    {:#x}: {}", s_Value, s_Count);

    if (s_List) {
        for (const auto& s_Site : s_Plan->Sites)
            std::println("{:#x} {:#x}", s_Site.Rva, s_Site.Value);
    }

    return 0;
}
