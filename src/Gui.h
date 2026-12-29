#pragma once

#include <string>

#include <imgui.h>

/**
 * The ImGui functions that the mod uses, from the right copy of ImGui.
 *
 * Up to v4.2.1 of the SDK, every mod links its own copy of ImGui and shares the SDK's context with it. Later versions
 * export ImGui from ZHMModSDK.dll instead, and build it with docking, which changes the layout of the context. Our own
 * copy would crash with that context, so use the functions of the SDK when it has them.
 *
 * Don't call functions in the ImGui namespace anywhere else.
 */
namespace Gui {
    /** Chooses the copy of ImGui. Returns false if there is none that works, in which case nothing may be drawn. */
    bool Init();

    bool Button(const char* p_Label);
    bool Begin(const char* p_Name, bool* p_Open, ImGuiWindowFlags p_Flags);
    void End();
    void Text(const std::string& p_Text);
    void TextWrapped(const std::string& p_Text, float p_WidthInFontSizes);
    void Separator();
    bool InputUInt(const char* p_Label, uint32_t* p_Value);
    bool IsItemDeactivatedAfterEdit();
}
