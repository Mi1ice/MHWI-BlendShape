#pragma once
#include "Expressions.hpp"
#include "Style.hpp"
#include <string_view>

namespace morphgui {
inline constexpr const char* equipmentParts[]{"身体", "腕部", "腰部", "头部", "腿部"};
inline constexpr const char* eyelids[]{"左眼睑", "右眼睑"};

inline void eyeChoice(panel::Expressions& state, const panel::EyeKey& key, unsigned eye) {
    const auto binding = state.find(key);
    bool selected = binding != state.bindings.end() && binding->selected;
    const bool other = selected && binding->eye != eye;
    ImGui::BeginDisabled(other);
    ImGui::PushID(key.name.c_str());
    if (ImGui::Checkbox("##bound", &selected)) state.select(key, eye, selected);
    ImGui::SameLine();
    ImGui::TextUnformatted(key.name.c_str());
    if (other) { ImGui::SameLine(); ImGui::TextDisabled("已绑定%s", eyelids[1-eye]); }
    ImGui::PopID();
    ImGui::EndDisabled();
}

inline void eyeCombo(panel::Expressions& state, const panel::EquipmentApi* api, unsigned eye) {
    size_t count = 0;
    std::string label = "未选择";
    for (const auto& b : state.bindings) {
        if (b.selected && b.eye == eye) { ++count; label = b.target.name; }
    }
    if (count > 1) label = "已选 " + std::to_string(count) + " 项";
    ImGui::SetNextItemWidth(-1);
    if (!ImGui::BeginCombo("##keys", label.c_str(), ImGuiComboFlags_HeightLarge)) return;
    static char search[256]{};
    if (ImGui::IsWindowAppearing()) {
        search[0] = '\0';
        ImGui::SetKeyboardFocusHere();
    }
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##search", "搜索形态键", search, sizeof(search));
    const std::string_view query(search);
    const auto matches = [&](const std::string& name) {
        const auto fold = [](char c) { return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c; };
        return query.empty() || std::search(name.begin(), name.end(), query.begin(), query.end(),
            [&](char a, char b) { return fold(a) == fold(b); }) != name.end();
    };
    if (api) state.refresh(*api, GetTickCount64());
    bool any = false;
    for (uint32_t part = 0; part < state.slots.size(); ++part) {
        const auto& slot = state.slots[part];
        for (uint32_t mesh = 0; mesh < slot.meshes.size(); ++mesh) {
            if (slot.meshes[mesh].empty()) continue;
            ImGui::PushID(static_cast<int>(part));
            ImGui::PushID(static_cast<int>(mesh));
            bool showHeading = true;
            for (const auto& name : slot.meshes[mesh]) {
                if (!matches(name)) continue;
                if (showHeading) {
                    ImGui::SeparatorText((std::string(equipmentParts[part]) + " · 子网格 " + std::to_string(mesh)).c_str());
                    showHeading = false;
                    any = true;
                }
                eyeChoice(state, {part, mesh, slot.model, name}, eye);
            }
            ImGui::PopID();
            ImGui::PopID();
        }
    }
    // Remembered keys may be absent after a gear change; they can still be removed.
    std::vector<panel::EyeKey> missing;
    for (const auto& b : state.bindings) {
        if (!b.selected || b.eye != eye) continue;
        const auto& k = b.target;
        if (!matches(k.name)) continue;
        const auto& s = state.slots[k.part];
        if (s.model != k.model || k.mesh >= s.meshes.size() ||
            std::find(s.meshes[k.mesh].begin(), s.meshes[k.mesh].end(), k.name) == s.meshes[k.mesh].end())
            missing.push_back(k);
    }
    if (!missing.empty()) ImGui::SeparatorText("暂不可用");
    for (const auto& k : missing) {
        ImGui::PushID(k.model.c_str());
        ImGui::PushID(static_cast<int>(k.mesh));
        ImGui::TextDisabled("%s · %s · 子网格 %u", equipmentParts[k.part], k.model.c_str(), k.mesh);
        eyeChoice(state, k, eye);
        ImGui::PopID();
        ImGui::PopID();
    }
    if (!any && missing.empty()) ImGui::TextDisabled("%s", query.empty() ? "没有可选的形态键" : "没有匹配的形态键");
    ImGui::EndCombo();
}

inline void expressionPage(panel::Expressions& state, const panel::EquipmentApi* api) {
    bool enabled = state.enabled;
    if (ImGui::Checkbox("启用自动表情", &enabled)) state.enable(enabled);
    if (ImGui::BeginTable("eye-bindings", 3, ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("表情", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("形态键", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("当前权重", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableHeadersRow();
        for (unsigned eye = 0; eye < 2; ++eye) {
            ImGui::PushID(static_cast<int>(eye));
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(eyelids[eye]);
            ImGui::TableSetColumnIndex(1);
            eyeCombo(state, api, eye);
            ImGui::TableSetColumnIndex(2);
            if (state.enabled && state.valid) ImGui::Text("%.2f", state.weights[eye]);
            else ImGui::TextUnformatted("—");
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if (!api) ImGui::TextDisabled("等待装备形态键运行时。");
    else if (state.retry) ImGui::TextDisabled("装备权重提交失败，正在重试。");
}
}
