#include "Gui.h"

#include <Windows.h>

namespace {
    struct Functions {
        decltype(&ImGui::Button) Button = &ImGui::Button;
        decltype(&ImGui::Begin) Begin = &ImGui::Begin;
        decltype(&ImGui::End) End = &ImGui::End;
        decltype(&ImGui::TextUnformatted) TextUnformatted = &ImGui::TextUnformatted;
        decltype(&ImGui::GetFontSize) GetFontSize = &ImGui::GetFontSize;
        decltype(&ImGui::PushTextWrapPos) PushTextWrapPos = &ImGui::PushTextWrapPos;
        decltype(&ImGui::PopTextWrapPos) PopTextWrapPos = &ImGui::PopTextWrapPos;
        decltype(&ImGui::Separator) Separator = &ImGui::Separator;
        decltype(&ImGui::InputScalar) InputScalar = &ImGui::InputScalar;
        decltype(&ImGui::IsItemDeactivatedAfterEdit) IsItemDeactivatedAfterEdit = &ImGui::IsItemDeactivatedAfterEdit;
    };

    // Our own copy, until Init finds the SDK's.
    Functions g_Functions;

    template <typename T>
    bool Load(const HMODULE p_Module, T& p_Function, const char* p_MangledName) {
        p_Function = reinterpret_cast<T>(GetProcAddress(p_Module, p_MangledName));
        return p_Function != nullptr;
    }
}

bool Gui::Init() {
    const HMODULE s_Sdk = GetModuleHandleW(L"ZHMModSDK.dll");

    if (!s_Sdk)
        return false;

    if (!GetProcAddress(s_Sdk, "?GetCurrentContext@ImGui@@YAPEAUImGuiContext@@XZ"))
        return true;

    // The mangled names include the parameter types, so a function that changed in a later version isn't found.
    Functions s_Functions;

    if (!Load(s_Sdk, s_Functions.Button, "?Button@ImGui@@YA_NPEBDAEBUImVec2@@@Z") ||
        !Load(s_Sdk, s_Functions.Begin, "?Begin@ImGui@@YA_NPEBDPEA_NH@Z") ||
        !Load(s_Sdk, s_Functions.End, "?End@ImGui@@YAXXZ") ||
        !Load(s_Sdk, s_Functions.TextUnformatted, "?TextUnformatted@ImGui@@YAXPEBD0@Z") ||
        !Load(s_Sdk, s_Functions.GetFontSize, "?GetFontSize@ImGui@@YAMXZ") ||
        !Load(s_Sdk, s_Functions.PushTextWrapPos, "?PushTextWrapPos@ImGui@@YAXM@Z") ||
        !Load(s_Sdk, s_Functions.PopTextWrapPos, "?PopTextWrapPos@ImGui@@YAXXZ") ||
        !Load(s_Sdk, s_Functions.Separator, "?Separator@ImGui@@YAXXZ") ||
        !Load(s_Sdk, s_Functions.InputScalar, "?InputScalar@ImGui@@YA_NPEBDHPEAXPEBX20H@Z") ||
        !Load(s_Sdk, s_Functions.IsItemDeactivatedAfterEdit, "?IsItemDeactivatedAfterEdit@ImGui@@YA_NXZ"))
        return false;

    g_Functions = s_Functions;
    return true;
}

bool Gui::Button(const char* p_Label) {
    return g_Functions.Button(p_Label, ImVec2(0, 0));
}

bool Gui::Begin(const char* p_Name, bool* p_Open, const ImGuiWindowFlags p_Flags) {
    return g_Functions.Begin(p_Name, p_Open, p_Flags);
}

void Gui::End() {
    g_Functions.End();
}

void Gui::Text(const std::string& p_Text) {
    g_Functions.TextUnformatted(p_Text.data(), p_Text.data() + p_Text.size());
}

void Gui::TextWrapped(const std::string& p_Text, const float p_WidthInFontSizes) {
    g_Functions.PushTextWrapPos(g_Functions.GetFontSize() * p_WidthInFontSizes);
    Text(p_Text);
    g_Functions.PopTextWrapPos();
}

void Gui::Separator() {
    g_Functions.Separator();
}

bool Gui::InputUInt(const char* p_Label, uint32_t* p_Value) {
    return g_Functions.InputScalar(p_Label, ImGuiDataType_U32, p_Value, nullptr, nullptr, nullptr, 0);
}

bool Gui::IsItemDeactivatedAfterEdit() {
    return g_Functions.IsItemDeactivatedAfterEdit();
}
