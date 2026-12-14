#pragma once
#include "Expressions.hpp"
#include "Style.hpp"
#include <string_view>

namespace morphgui {
inline constexpr const char* equipmentParts[]{"身体", "腕部", "腰部", "头部", "腿部"};
inline constexpr const char* expressionNames[]{"BlinkLeft", "BlinkRight", "JawOpen", "LipOpen", "MouthOpen"};

inline bool matchesKey(std::string_view name, std::string_view query) {
    const auto fold = [](char c) { return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c; };
    return query.empty() || std::search(name.begin(), name.end(), query.begin(), query.end(),
        [&](char a, char b) { return fold(a) == fold(b); }) != name.end();
}

inline void expressionCombo(Expressions& state, mapping::Rule rule) {
    const auto entries = state.session->Entries();
    size_t count = 0;
    std::string label = "未选择";
    for (const auto& e : entries) {
        if (e.selected && e.binding.rule == rule) { ++count; label = e.binding.target.name; }
    }
    if (count > 1) label = "已选 " + std::to_string(count) + " 项";
    ImGui::SetNextItemWidth(-1);
    if (!ImGui::BeginCombo("##keys", label.c_str(), ImGuiComboFlags_HeightLarge)) return;
    state.enumerate = true;
    static char search[256]{};
    if (ImGui::IsWindowAppearing()) {
        search[0] = '\0';
        ImGui::SetKeyboardFocusHere();
    }
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##search", "搜索形态键", search, sizeof(search));
    const std::string_view query(search);
    bool any = false;
    for (uint32_t part = 0; part < state.slots.size(); ++part) {
        const auto& slot = state.slots[part];
        if (!slot.handle) continue;
        for (uint32_t mesh = 0; mesh < slot.meshes.size(); ++mesh) {
            ImGui::PushID(static_cast<int>(part));
            ImGui::PushID(static_cast<int>(mesh));
            ImGui::PushID(reinterpret_cast<void*>(static_cast<uintptr_t>(slot.wear)));
            bool heading = true;
            for (const auto& name : slot.meshes[mesh]) {
                if (!matchesKey(name, query)) continue;
                if (heading) {
                    ImGui::SeparatorText((std::string(equipmentParts[part]) + " · 子网格 " + std::to_string(mesh)).c_str());
                    ImGui::TextDisabled("%s", slot.model.c_str());
                    heading = false;
                    any = true;
                }
                const mapping::Target target{part, mesh, slot.model, name};
                const auto it = std::ranges::find_if(entries, [&](const auto& e) {
                    return e.selected && e.binding.target == target;
                });
                bool selected = it != entries.end();
                const bool other = selected && it->binding.rule != rule;
                ImGui::BeginDisabled(other);
                ImGui::PushID(name.c_str());
                if (ImGui::Checkbox("##bound", &selected))
                    state.post([&state, target, rule, selected] {
                        if (selected) state.session->Bind({target, rule});
                        else state.session->Unbind(target);
                    });
                ImGui::SameLine();
                ImGui::TextUnformatted(name.c_str());
                if (other) { ImGui::SameLine(); ImGui::TextDisabled("已绑定 %s", expressionNames[int(it->binding.rule)]); }
                ImGui::PopID();
                ImGui::EndDisabled();
            }
            ImGui::PopID();
            ImGui::PopID();
            ImGui::PopID();
        }
    }
    // A remembered target can be removed even while its model or key is absent.
    bool missing = false;
    for (const auto& e : entries) {
        const auto& target = e.binding.target;
        if (!e.selected || e.binding.rule != rule || !matchesKey(target.name, query)) continue;
        const auto& slot = state.slots[target.part];
        if (slot.handle && slot.model == target.model && target.mesh < slot.meshes.size() &&
            std::ranges::find(slot.meshes[target.mesh], target.name) != slot.meshes[target.mesh].end()) continue;
        if (!missing) ImGui::SeparatorText("暂不可用");
        missing = true;
        ImGui::TextDisabled("%s · 子网格 %u · %s", equipmentParts[target.part], target.mesh, target.model.c_str());
        ImGui::PushID(&e);
        bool selected = true;
        if (ImGui::Checkbox("##remove", &selected))
            state.post([&state, target] { state.session->Unbind(target); });
        ImGui::SameLine();
        ImGui::TextUnformatted(target.name.c_str());
        ImGui::PopID();
    }
    if (!any && !missing) ImGui::TextDisabled("等待可用的形态键");
    ImGui::EndCombo();
}

inline void expressionPage(Expressions& state) {
    bool enabled = state.enabled;
    if (ImGui::Checkbox("启用自动表情", &enabled)) state.post([&state, enabled] { state.enable(enabled); });
    ImGui::SameLine();
    bool measure = state.measure;
    if (ImGui::Checkbox("性能统计", &measure)) state.post([&state, measure] { state.measure = measure; });
    const auto& d = state.session->Last();
    constexpr const char* poses[]{"无新帧", "不完整", "不支持", "来源丢失", "身份变化", "外观变化",
                                  "姿态无效", "就绪", "部分有效", "已过期"};
    using Installation = Expressions::Installation;
    if (state.installation == Installation::CreateFailed) {
        const bool exhausted = state.autoRetries == state.retrySeconds.size();
        if (exhausted) ui::Line("自动重试已结束，可稍后手动重试。", ui::Tone::Error);
        else if (!d.status) ui::Line("自动重试已暂停，等待符合条件的目标。", ui::Tone::Muted);
        else ImGui::TextColored(ui::Color(ui::Tone::Error), "原生采集 Hook 创建失败，%lld 秒后自动重试（%zu/%zu）",
                                std::chrono::ceil<std::chrono::seconds>(state.retryRemaining).count(),
                                state.autoRetries + 1, state.retrySeconds.size());
        if (d.status && ImGui::Button(exhausted ? "重试安装" : "立即重试"))
            state.post([&state] { state.installation = Installation::Pending; });
    } else if (state.installation == Installation::Failed)
        ui::Line("原生采集校验或启用失败，本次游戏中已停止安装。", ui::Tone::Error);
    else if (state.installation == Installation::Installing) ImGui::TextUnformatted("正在安装原生采集…");
    else ImGui::Text("原生姿态 · %s   更新 #%llu", d.status ? poses[int(*d.status)] : "空闲", d.sequence);
    if (state.measure && state.seconds > 0) {
        const auto mean = [](Expressions::Timing::Clock::duration t, unsigned n) {
            return n ? std::chrono::duration<double, std::micro>(t).count() / n : 0.;
        };
        const auto& t = state.last;
        ImGui::Text("轮询 %.1f Hz   求值 %.1f Hz   批写 %.1f Hz", state.lastTicks / state.seconds,
                    t.samples / state.seconds, t.batches / state.seconds);
        ImGui::TextWrapped("平均每次 (us)   更新 %.2f   Latest %.2f   几何与语义 %.2f   批写 %.2f",
            mean(state.lastUpdates, state.lastTicks), mean(t.latest, t.polls),
            mean(t.evaluate, t.samples), mean(t.submit, t.batches));
    }
    if (ImGui::BeginTable("expression-bindings", 3, ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("表情", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("形态键", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("信号", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableHeadersRow();
        const auto& s = d.signals;
        const auto row = [&](mapping::Rule rule, const semantic::Signal& signal) {
            constexpr const char* states[]{"未请求", "不支持", "不可用", "无效"};
            ImGui::PushID(int(rule));
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(expressionNames[int(rule)]);
            ImGui::TableSetColumnIndex(1);
            expressionCombo(state, rule);
            ImGui::TableSetColumnIndex(2);
            if (signal.status == semantic::Status::Valid) ImGui::Text("%.4f", signal.value);
            else ImGui::TextDisabled("%s", states[int(signal.status)]);
            ImGui::PopID();
        };
        row(mapping::Rule::BlinkLeft, s.blinkLeft);
        row(mapping::Rule::BlinkRight, s.blinkRight);
        row(mapping::Rule::LipOpen, s.lipOpen);
        ImGui::EndTable();
    }
}
}
