#pragma once

#include <atomic>
#include <cstdint>
#include <string>

#include <IPluginInterface.h>

#include "PatchPlanner.h"

class EntityLimitExtender : public IPluginInterface {
public:
    ~EntityLimitExtender() override;

    void Init() override;
    void OnDrawMenu() override;
    void OnDrawUI(bool p_HasFocus) override;

private:
    /** Raises the limit. Returns a description of what went wrong, or an empty string. */
    std::string ApplyPatches(const PatchPlanner::Plan& p_Plan, uint32_t p_Capacity);

    void InstallUsageHook(const PatchPlanner::Plan& p_Plan);

    using SerializeReferences_t = void(__fastcall*)(uintptr_t p_SaveSystem);
    static void __fastcall SerializeReferencesDetour(uintptr_t p_SaveSystem);

    static SerializeReferences_t s_OriginalSerializeReferences;
    static PatchPlanner::SerializeReferences s_Offsets;
    static uint32_t s_CountOffset;
    static std::atomic<uint32_t> s_Limit;
    static std::atomic<uint32_t> s_LastSaveCount;

    void* m_HookTarget = nullptr;
    bool m_CanDraw = false;
    bool m_ShowWindow = false;
    /** The limit to use from the next start of the game. */
    uint32_t m_ConfiguredLimit = 0;
    std::string m_Error;
};

DECLARE_ZHM_PLUGIN(EntityLimitExtender)
