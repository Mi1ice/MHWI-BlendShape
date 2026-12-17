#pragma once
#include <algorithm>
#include <imgui_internal.h>

namespace morphgui {
struct PanelLayout {
    float fraction{1.f/3};

    bool begin(bool& opened) {
        const auto* viewport = ImGui::GetMainViewport();
        const auto size = viewport->WorkSize;
        const float minimum = std::min(360.f, size.x/3);
        const float width = std::clamp(fraction * size.x, minimum, size.x*2/3);
        ImGui::SetNextWindowPos(viewport->WorkPos);
        ImGui::SetNextWindowSize({width, size.y});
        if (!ImGui::Begin("MHWI-BlendShape###MHWI-BlendShape", &opened,
                ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse |
                ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) return false;

        // Use the right padding as a grip, outside the scrolling child and its scrollbar.
        const auto rect = ImGui::GetCurrentWindow()->Rect();
        const ImRect edge({rect.Max.x-7, rect.Min.y}, rect.Max);
        const auto id = ImGui::GetID("##panel-width");
        ImGui::PushClipRect(rect.Min, rect.Max, false);
        ImGui::KeepAliveID(id);
        bool hovered{}, held{};
        ImGui::ButtonBehavior(edge, id, &hovered, &held, ImGuiButtonFlags_NoNavFocus);
        if (hovered || held) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
        if (held && size.x > 0) {
            const float next = ImGui::GetIO().MousePos.x - rect.Min.x - ImGui::GetCurrentContext()->ActiveIdClickOffset.x + edge.GetWidth();
            fraction = std::clamp(next, minimum, size.x*2/3) / size.x;
        }
        const auto color = held ? ImGuiCol_SeparatorActive : hovered ? ImGuiCol_SeparatorHovered : ImGuiCol_Separator;
        ImGui::GetWindowDrawList()->AddRectFilled({edge.Max.x-2,edge.Min.y}, edge.Max, ImGui::GetColorU32(color));
        ImGui::PopClipRect();
        return true;
    }
};
}
