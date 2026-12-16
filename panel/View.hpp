#pragma once
#include "Style.hpp"
#include "preview.h"
#include "ExpressionView.hpp"
#include <cmath>
#include <iterator>

namespace morphgui {

inline const char* reloadMessage(int result) {
    switch (result) {
    case MHWI_PREVIEW_LOADED: return "重载成功，已载入新形状。";
    case MHWI_PREVIEW_RETAINED_UNREADABLE: return "无法读取文件，仍在预览上次成功加载的版本。";
    case MHWI_PREVIEW_RETAINED_INVALID: return "文件格式无效，仍在预览上次成功加载的版本。";
    case MHWI_PREVIEW_RETAINED_BASE_MISMATCH: return "基础网格不匹配，仍在预览上次成功加载的版本。";
    case MHWI_PREVIEW_RETAINED_TOO_LARGE: return "本次加载的容量或内存不足，仍在预览上次成功加载的版本。";
    default: return "重载被拒绝，请重新选择当前装备和子网格。";
    }
}

struct View {
    panel::Preview preview;
    Expressions expressions;
    MHWI_EquipmentInfo info{};
    uint64_t wear{};
    std::vector<uint32_t> counts;
    struct Weight { float value{}; bool mixed{}; };
    std::vector<std::optional<Weight>> weights;
    char search[256]{};
    std::vector<uint32_t> filtered;
    bool resetScroll{};
    uint32_t status{}, first{}, limit{};
    bool refresh{};
    uint32_t part = MHWI_BODY, mesh = panel::allMeshes;
    bool connected = false;
    bool incompatible{}, reloaded{};
    std::string configurationError;
    const char* notice = "";
    ui::Tone tone = ui::Tone::Muted;
    uint64_t noticeHandle = 0;
    uint32_t noticeMesh = 0;

    void message(const char* text, ui::Tone color, uint64_t handle) {
        notice = text;
        tone = color;
        noticeHandle = handle;
        noticeMesh = mesh;
    }

    void filterKeys() {
        filtered.clear();
        const std::string_view query(search);
        for (uint32_t i = 0; i < preview.keys.size(); ++i)
            if (matchesKey(preview.keys[i].name, query)) filtered.push_back(i);
        first = 0;
        limit = 32;
        resetScroll = true;
    }

    bool controlled(uint32_t index) const {
        const auto& key = preview.keys[index];
        mapping::Target target{part, 0, info.model_path, key.name};
        for (const auto& member : key.members) {
            target.mesh = member.mesh;
            if (expressions.session->Controls(wear, target)) return true;
        }
        return false;
    }

    void edit(uint32_t index, float weight) {
        if (!std::isfinite(weight) || weight < 0 || weight > 1) {
            message("请输入 0 到 1 之间的权重。", ui::Tone::Warning, preview.handle);
            return;
        }
        const auto handle = preview.handle;
        expressions.post([this, handle, slot = part, ordinal = mesh, index, weight] {
            const auto current = preview.api.wear(handle);
            if (!current || current != wear || handle != preview.handle || handle != info.generation || part != slot ||
                mesh != ordinal || preview.ordinal != ordinal) {
                message("选择已过期，请重新选择目标。", ui::Tone::Warning, 0);
                return;
            }
            if (controlled(index)) {
                message("自动控制或待恢复中，无法手动编辑。", ui::Tone::Warning, handle);
                return;
            }
            const auto result = preview.set(index, weight);
            if (result == MHWI_GROUP_ACCEPTED) notice = "";
            else message(result == MHWI_GROUP_STALE ? "选择已过期，请重新选择目标。" : "运行时拒绝了这次调权。",
                         ui::Tone::Warning, result == MHWI_GROUP_STALE ? 0 : handle);
        });
    }

    // Called by the worker after control changes. Read only the visible range.
    void refreshPreview() {
        refresh = false;
        info = {};
        if (!preview.api.at(part, &info) || !info.model_path[0] || !info.mesh_count) return;
        if (mesh >= info.mesh_count) mesh = panel::allMeshes;
        if (preview.handle != info.generation) {
            counts.resize(info.mesh_count);
            for (uint32_t i = 0; i < info.mesh_count; ++i)
                if (!preview.api.mesh(info.generation, i, &counts[i])) { info = {}; return; }
            wear = preview.api.wear(info.generation);
            if (!wear) { info = {}; return; }
        }
        if (preview.handle != info.generation || preview.ordinal != mesh) {
            if (!preview.select(info, mesh)) return;
            weights.assign(preview.keys.size(), {});
            filterKeys();
        }
        if (weights.empty()) {
            if (mesh != panel::allMeshes && !preview.api.status(info.generation, mesh, &status)) status = UINT32_MAX;
            return;
        }
        for (uint32_t row = first; row < limit && row < filtered.size(); ++row) {
            const auto i = filtered[row];
            Weight value;
            if (preview.read(i, value.value, &value.mixed)) weights[i] = value;
            else weights[i].reset();
        }
    }

    void rows() {
        if (!ImGui::BeginTable("shape-keys", 2, ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_RowBg |
            ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY, ImVec2(0, -1))) return;
        if (resetScroll) { ImGui::SetScrollY(0.f); resetScroll = false; }
        ImGui::TableSetupColumn("形态键", ImGuiTableColumnFlags_WidthStretch, 1.3f);
        ImGui::TableSetupColumn("权重", ImGuiTableColumnFlags_WidthStretch, 1.8f);
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableHeadersRow();
        // Reserve the same height for every row, including locked and unread keys.
        ImGui::TableSetColumnIndex(1);
        const float width = ImGui::GetContentRegionAvail().x;
        const float field = ImGui::CalcTextSize("0.0000000").x + 2 * ImGui::GetStyle().FramePadding.x;
        const bool beside = width > 2 * field;
        const float rowHeight = ImGui::GetFrameHeight() + 2 * ImGui::GetStyle().CellPadding.y
            + (beside ? 0.f : ImGui::GetFrameHeightWithSpacing());
        ImGui::PushID(reinterpret_cast<const void*>(static_cast<uintptr_t>(preview.handle)));
        ImGui::PushID(static_cast<int>(mesh));
        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(filtered.size()), rowHeight);
        first = static_cast<uint32_t>(filtered.size());
        limit = 0;
        while (clipper.Step()) for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
            first = std::min(first, static_cast<uint32_t>(row));
            limit = static_cast<uint32_t>(row + 1);
            const auto i = filtered[row];
            ImGui::PushID(static_cast<int>(i));
            ImGui::TableNextRow(0, rowHeight);
            ImGui::TableSetColumnIndex(0);
            ImGui::AlignTextToFramePadding();
            ui::Line(preview.keys[i].name.c_str());
            ImGui::TableSetColumnIndex(1);
            if (controlled(i)) {
                ImGui::TextDisabled("自动控制 / 待恢复");
                if (weights[i]) {
                    ImGui::SameLine();
                    if (weights[i]->mixed) ImGui::TextDisabled("多值");
                    else ImGui::Text("%.4f", weights[i]->value);
                }
            } else if (weights[i]) {
                float value = weights[i]->value;
                const bool mixed = weights[i]->mixed;
                ImGui::SetNextItemWidth(beside ? width - field - ImGui::GetStyle().ItemInnerSpacing.x : width);
                if (ImGui::SliderFloat("##slider", &value, 0, 1, mixed ? "多值" : "", ImGuiSliderFlags_AlwaysClamp |
                    ImGuiSliderFlags_NoRoundToFormat | ImGuiSliderFlags_NoInput) ||
                    (mixed && ImGui::IsItemClicked())) edit(i, value);
                if (beside) ImGui::SameLine(0, ImGui::GetStyle().ItemInnerSpacing.x);
                ImGui::SetNextItemWidth(beside ? field : width);
                ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, mixed);
                if (ImGui::InputFloat("##weight", &value, 0, 0, "%.7g", ImGuiInputTextFlags_EnterReturnsTrue))
                    edit(i, value);
                ImGui::PopItemFlag();
            } else ui::Line("等待读取", ui::Tone::Muted);
            ImGui::PopID();
        }
        ImGui::PopID();
        ImGui::PopID();
        ImGui::EndTable();
    }

    void draw() {
        if (!connected) {
            ui::Line(incompatible ? "缺少必要接口，请更新 MHWI-BlendShape Runtime。" :
                     "等待装备形态键运行时。", ui::Tone::Warning);
            return;
        }
        if (!configurationError.empty()) ui::Line(configurationError.c_str(), ui::Tone::Warning);
        if (!ImGui::BeginTabBar("panel-tabs")) return;
        if (ImGui::BeginTabItem("装备形态键")) {
            refresh = true;
            equipment();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("自动表情")) {
            expressionPage(expressions);
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
        if ((refresh || expressions.enumerate) && expressions.wake) SetEvent(expressions.wake);
    }

    void equipment() {
        // Stale writes refer to the previous selection, even if the new gear has no keys.
        if (*notice && !noticeHandle) ImGui::TextWrapped("%s", notice);
        if (ImGui::BeginCombo("装备部位", equipmentParts[part])) {
            for (uint32_t i = 0; i < std::size(equipmentParts); ++i) {
                if (ImGui::Selectable(equipmentParts[i], i == part) && part != i) {
                    part = i;
                    mesh = panel::allMeshes;
                    search[0] = '\0';
                    info = {};
                    notice = "";
                }
            }
            ImGui::EndCombo();
        }
        if (!info.model_path[0]) {
            ui::Line("此部位没有可枚举的装备。", ui::Tone::Muted);
            return;
        }
        ui::Line(info.model_path, ui::Tone::Muted);
        if (!info.mesh_count) { ui::Line("没有 LOD 0 子网格。"); return; }
        if (mesh >= info.mesh_count) mesh = panel::allMeshes;
        const bool all = mesh == panel::allMeshes;
        if (ImGui::BeginCombo("LOD 0 子网格", all ? "全部子网格" : std::to_string(mesh).c_str())) {
            if (ImGui::Selectable("全部子网格", all)) { mesh = panel::allMeshes; notice = ""; }
            for (uint32_t i = 0; i < info.mesh_count; ++i) {
                const std::string label = std::to_string(i) + "   (" + std::to_string(counts[i]) + " 个键)";
                if (ImGui::Selectable(label.c_str(), i == mesh)) { mesh = i; notice = ""; }
            }
            ImGui::EndCombo();
        }
        if (preview.handle != info.generation || preview.ordinal != mesh) { ui::Line("等待读取。"); return; }
        if (noticeHandle && (noticeHandle != info.generation || noticeMesh != mesh)) notice = "";
        if (preview.keys.empty()) {
            if (all) { ui::Line("此部位没有可用的形态键。", ui::Tone::Muted); return; }
            constexpr const char* states[]{"未配置形态键。", "没有可用的键。", "无法读取数据文件。",
                                            "数据文件格式无效。", "基础网格不匹配。"};
            ui::Line(status < std::size(states) ? states[status] : "状态未知。");
            return;
        }
        const auto width = ImGui::GetContentRegionAvail().x;
        ImGui::BeginDisabled(all);
        if (ImGui::Button("重载当前子网格")) {
            expressions.post([this, handle = preview.handle, ordinal = mesh, slot = part] {
                const int result = preview.api.reload(handle, ordinal);
                reloaded = reloaded || result == MHWI_PREVIEW_LOADED;
                MHWI_EquipmentInfo current{};
                if (slot != part || ordinal != mesh || !preview.api.at(slot, &current)) return;
                message(reloadMessage(result), result == MHWI_PREVIEW_LOADED ? ui::Tone::Success : ui::Tone::Warning,
                        current.generation);
            });
        }
        ImGui::EndDisabled();
        if (all && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("请先选择要重载的子网格");
        const float searchWidth = (std::min)(width * .37f, ImGui::GetFontSize() * 20);
        ImGui::SameLine(0, (std::max)(ImGui::GetStyle().ItemSpacing.x, width - ImGui::GetItemRectSize().x - searchWidth));
        ImGui::SetNextItemWidth(-1);
        if (ImGui::InputTextWithHint("##key-search", "搜索形态键", search, sizeof(search))) filterKeys();
        if (*notice && noticeHandle) { ImGui::PushStyleColor(ImGuiCol_Text, ui::Color(tone)); ImGui::TextWrapped("%s", notice); ImGui::PopStyleColor(); }
        if (filtered.empty()) ui::Line("没有匹配的形态键。", ui::Tone::Muted);
        else rows();
    }
};
}
