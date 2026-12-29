#include "EntityLimitExtender.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <string_view>

#include <Globals.h>
#include <IconsMaterialDesign.h>
#include <Logging.h>

#include <Glacier/ZModule.h>

#include <MinHook.h>

#include "Gui.h"

namespace {
    constexpr std::string_view c_SettingsSection = "general";
    constexpr std::string_view c_LimitSetting = "limit";

    constexpr uint32_t c_DefaultLimit = 2'000'000;

    // The table takes 8 bytes per entry, and saves need several times that while they are being written.
    constexpr uint32_t c_MaxLimit = 10'000'000;

    // Keeps the members after the entries aligned the way they were.
    constexpr uint32_t c_LimitGranularity = 16;

    constexpr uint32_t c_WarnPercent = 80;

    uint32_t ClampLimit(const uint64_t p_Limit, const uint32_t p_Minimum) {
        const auto s_Limit = static_cast<uint32_t>(std::clamp<uint64_t>(p_Limit, p_Minimum, c_MaxLimit));
        return s_Limit - s_Limit % c_LimitGranularity;
    }

    std::filesystem::path GetGameExecutable() {
        std::wstring s_Path(MAX_PATH, L'\0');

        while (true) {
            const DWORD s_Length = GetModuleFileNameW(nullptr, s_Path.data(), static_cast<DWORD>(s_Path.size()));

            if (s_Length < s_Path.size()) {
                s_Path.resize(s_Length);
                return s_Path;
            }

            s_Path.resize(s_Path.size() * 2);
        }
    }
}

EntityLimitExtender::SerializeReferences_t EntityLimitExtender::s_OriginalSerializeReferences = nullptr;
PatchPlanner::SerializeReferences EntityLimitExtender::s_Offsets = {};
uint32_t EntityLimitExtender::s_CountOffset = 0;
std::atomic<uint32_t> EntityLimitExtender::s_Limit = 0;
std::atomic<uint32_t> EntityLimitExtender::s_LastSaveCount = 0;

EntityLimitExtender::~EntityLimitExtender() {
    // The patches stay in place. They don't depend on this mod being loaded, and undoing them while a save is in
    // progress would corrupt memory.
    if (m_HookTarget) {
        MH_DisableHook(m_HookTarget);
        MH_RemoveHook(m_HookTarget);
        MH_Uninitialize();
    }
}

void EntityLimitExtender::Init() {
    m_CanDraw = Gui::Init();

    if (!m_CanDraw)
        Logger::Warn(
            "[EntityLimitExtender] This version of the SDK is not supported by the mod's menu, so it is turned off. "
            "Raising the limit is not affected by that."
        );

    m_ConfiguredLimit = ClampLimit(GetSettingUInt(c_SettingsSection, c_LimitSetting, c_DefaultLimit), c_LimitGranularity);

    const auto s_Plan = PatchPlanner::CreatePlan(GetGameExecutable());

    if (!s_Plan) {
        m_Error = "This version of the game is not supported: " + s_Plan.error() + ".";
        Logger::Error("[EntityLimitExtender] {} The limit was not changed.", m_Error);
        return;
    }

    m_ConfiguredLimit = std::max(m_ConfiguredLimit, s_Plan->TableLayout.Capacity);
    m_Error = ApplyPatches(*s_Plan, m_ConfiguredLimit);

    if (!m_Error.empty()) {
        Logger::Error("[EntityLimitExtender] {} The limit was not changed.", m_Error);
        return;
    }

    InstallUsageHook(*s_Plan);
}

std::string EntityLimitExtender::ApplyPatches(const PatchPlanner::Plan& p_Plan, const uint32_t p_Capacity) {
    const auto s_Base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    const auto& s_Layout = p_Plan.TableLayout;

    // Mods can be reloaded, in which case the game is already patched, possibly with a different limit.
    uint32_t s_CurrentCapacity = s_Layout.Capacity;

    for (const auto& s_Site : p_Plan.Sites) {
        if (s_Site.Kind == PatchPlanner::SiteKind::Capacity) {
            std::memcpy(&s_CurrentCapacity, reinterpret_cast<const void*>(s_Base + s_Site.Rva), sizeof(uint32_t));
            break;
        }
    }

    // Check every instruction before changing any of them.
    for (const auto& s_Site : p_Plan.Sites) {
        auto s_Expected = s_Site.Instruction;
        const uint32_t s_Value = PatchPlanner::PatchedValue(s_Site, s_Layout, s_CurrentCapacity);
        std::memcpy(s_Expected.data() + (s_Site.Rva - s_Site.InstructionRva), &s_Value, sizeof(s_Value));

        if (std::memcmp(reinterpret_cast<const void*>(s_Base + s_Site.InstructionRva), s_Expected.data(), s_Expected.size()) != 0)
            return fmt::format(
                "The game's code at {:#x} was changed by something else. Another mod may be incompatible with this one.",
                s_Site.InstructionRva
            );
    }

    if (s_CurrentCapacity != s_Layout.Capacity) {
        s_Limit = s_CurrentCapacity;
        Logger::Info("[EntityLimitExtender] The entity limit is already raised to {}.", s_CurrentCapacity);
        return {};
    }

    // Changing the layout of a table that is in use would corrupt memory, so only do it before there can be any.
    if (Globals::Hitman5Module->IsEngineInitialized())
        return "Restart the game to raise the limit. It can only be changed while the game is starting.";

    if (p_Capacity == s_Layout.Capacity) {
        s_Limit = p_Capacity;
        return {};
    }

    const auto [s_First, s_Last] = std::ranges::minmax_element(p_Plan.Sites, {}, &PatchPlanner::Site::Rva);
    auto* s_Start = reinterpret_cast<void*>(s_Base + s_First->Rva);
    const size_t s_Size = s_Last->Rva - s_First->Rva + sizeof(uint32_t);

    DWORD s_OldProtection;

    if (!VirtualProtect(s_Start, s_Size, PAGE_EXECUTE_READWRITE, &s_OldProtection))
        return fmt::format("Could not make the game's code writable (error {}).", GetLastError());

    for (const auto& s_Site : p_Plan.Sites) {
        const uint32_t s_Value = PatchPlanner::PatchedValue(s_Site, s_Layout, p_Capacity);
        std::memcpy(reinterpret_cast<void*>(s_Base + s_Site.Rva), &s_Value, sizeof(s_Value));
    }

    VirtualProtect(s_Start, s_Size, s_OldProtection, &s_OldProtection);
    FlushInstructionCache(GetCurrentProcess(), s_Start, s_Size);

    s_Limit = p_Capacity;
    Logger::Info(
        "[EntityLimitExtender] Raised the entity limit from {} to {} ({} patches).", s_Layout.Capacity, p_Capacity,
        p_Plan.Sites.size()
    );

    return {};
}

void EntityLimitExtender::InstallUsageHook(const PatchPlanner::Plan& p_Plan) {
    s_Offsets = p_Plan.Serialize;
    s_CountOffset = s_Limit * static_cast<uint32_t>(sizeof(uint64_t));

    // This is our own copy of MinHook, separate from the SDK's.
    if (const auto s_Status = MH_Initialize(); s_Status != MH_OK) {
        Logger::Warn("[EntityLimitExtender] Could not initialize MinHook ({}).", MH_StatusToString(s_Status));
        return;
    }

    auto* s_Target = reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)) + s_Offsets.Rva);

    auto s_Status = MH_CreateHook(
        s_Target, reinterpret_cast<void*>(&SerializeReferencesDetour),
        reinterpret_cast<void**>(&s_OriginalSerializeReferences)
    );

    if (s_Status == MH_OK)
        s_Status = MH_EnableHook(s_Target);

    if (s_Status != MH_OK) {
        // The limit is raised either way. Only the reporting is missing.
        Logger::Warn("[EntityLimitExtender] Could not hook saving ({}). Usage won't be shown.", MH_StatusToString(s_Status));
        MH_Uninitialize();
        return;
    }

    m_HookTarget = s_Target;
}

void __fastcall EntityLimitExtender::SerializeReferencesDetour(const uintptr_t p_SaveSystem) {
    const auto s_Job = *reinterpret_cast<uintptr_t*>(p_SaveSystem + s_Offsets.JobOffset);
    const auto s_Table = *reinterpret_cast<uintptr_t*>(s_Job + s_Offsets.TableOffset);
    const uint32_t s_Count = *reinterpret_cast<uint32_t*>(s_Table + s_CountOffset);
    const uint32_t s_CurrentLimit = s_Limit;

    s_LastSaveCount = s_Count;

    if (s_Count >= static_cast<uint64_t>(s_CurrentLimit) * c_WarnPercent / 100)
        Logger::Warn(
            "[EntityLimitExtender] This save uses {} of {} entity references. Going over the limit crashes the game, so raise it.",
            s_Count, s_CurrentLimit
        );
    else
        Logger::Info("[EntityLimitExtender] This save uses {} of {} entity references.", s_Count, s_CurrentLimit);

    s_OriginalSerializeReferences(p_SaveSystem);
}

void EntityLimitExtender::OnDrawMenu() {
    if (m_CanDraw && Gui::Button(ICON_MD_DATA_ARRAY " ENTITY LIMIT"))
        m_ShowWindow = !m_ShowWindow;
}

void EntityLimitExtender::OnDrawUI(const bool p_HasFocus) {
    if (!m_CanDraw || !p_HasFocus || !m_ShowWindow)
        return;

    if (Gui::Begin(ICON_MD_DATA_ARRAY " Entity Limit", &m_ShowWindow, ImGuiWindowFlags_AlwaysAutoResize)) {
        const uint32_t s_CurrentLimit = s_Limit;

        if (!m_Error.empty()) {
            Gui::TextWrapped(m_Error, 30.f);
        }
        else {
            Gui::Text(fmt::format("Current limit: {}", s_CurrentLimit));

            if (const uint32_t s_Count = s_LastSaveCount; s_Count != 0)
                Gui::Text(fmt::format("Last save: {} ({:.1f}%)", s_Count, 100.0 * s_Count / s_CurrentLimit));
            else
                Gui::Text("Last save: none yet");
        }

        Gui::Separator();
        Gui::InputUInt("Limit", &m_ConfiguredLimit);

        if (Gui::IsItemDeactivatedAfterEdit()) {
            // The game's own limit is applied as the minimum on startup, where it is known.
            m_ConfiguredLimit = ClampLimit(m_ConfiguredLimit, c_LimitGranularity);
            SetSettingUInt(c_SettingsSection, c_LimitSetting, m_ConfiguredLimit);
        }

        if (m_ConfiguredLimit != s_CurrentLimit)
            Gui::Text("Restart the game to apply the new limit.");
    }
    Gui::End();
}

DEFINE_ZHM_PLUGIN(EntityLimitExtender);
