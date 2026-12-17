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

inline void expressionCombo(auto& view, mapping::Rule rule) {
    auto& expressions = view.expressions;
    const auto entries = expressions.session->Entries();
    size_t count = 0;
    std::string label = "未选择";
    for (const auto& e : entries) {
        if (e.selected && expressions.slots[e.binding.target.part].id.wear && e.binding.rule == rule) { ++count; label = e.binding.target.name; }
    }
    if (count > 1) label = "已选 " + std::to_string(count) + " 项";
    ImGui::SetNextItemWidth(-1);
    if (!ImGui::BeginCombo("##keys", label.c_str(), ImGuiComboFlags_HeightLarge)) return;
    expressions.enumerate = true;
    static char search[256]{};
    if (ImGui::IsWindowAppearing()) {
        search[0] = '\0';
        ImGui::SetKeyboardFocusHere();
    }
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##search", "搜索形态键", search, sizeof(search));
    const std::string_view query(search);
    bool any = false;
    for (uint32_t part = 0; part < expressions.slots.size(); ++part) {
        const auto& slot = expressions.slots[part];
        if (!slot.complete) continue;
        for (uint32_t mesh = 0; mesh < slot.meshes.size(); ++mesh) {
            ImGui::PushID(static_cast<int>(part));
            ImGui::PushID(static_cast<int>(mesh));
            ImGui::PushID(reinterpret_cast<void*>(static_cast<uintptr_t>(slot.id.wear)));
            bool heading = true;
            for (const auto& name : slot.meshes[mesh]) {
                if (!matchesKey(name, query)) continue;
                if (heading) {
                    ImGui::SeparatorText((std::string(equipmentParts[part]) + " · 子网格 " + std::to_string(mesh)).c_str());
                    ImGui::TextDisabled("%s", slot.id.file.model.c_str());
                    heading = false;
                    any = true;
                }
                const mapping::Target target{part, mesh, slot.id.file.model, name};
                const auto it = std::ranges::find_if(entries, [&](const auto& e) {
                    return e.selected && e.binding.target == target;
                });
                bool selected = it != entries.end();
                const bool other = selected && it->binding.rule != rule;
                const bool unique = !slot.duplicates.contains({mesh, name});
                ImGui::BeginDisabled(other || !unique);
                ImGui::PushID(&name);
                if (ImGui::Checkbox("##bound", &selected))
                    view.binding(slot.id, {mesh, name}, rule, selected);
                ImGui::SameLine();
                ImGui::TextUnformatted(name.c_str());
                if (!unique) { ImGui::SameLine(); ImGui::TextDisabled("键名不唯一"); }
                if (other) { ImGui::SameLine(); ImGui::TextDisabled("已绑定 %s", expressionNames[int(it->binding.rule)]); }
                ImGui::PopID();
                ImGui::EndDisabled();
            }
            ImGui::PopID();
            ImGui::PopID();
            ImGui::PopID();
        }
    }
    // Only confirmed missing keys on a currently worn model are removable here.
    bool missing = false;
    for (const auto& e : entries) {
        const auto& target = e.binding.target;
        if (!e.selected || e.binding.rule != rule || !matchesKey(target.name, query)) continue;
        const auto& slot = expressions.slots[target.part];
        if (!slot.id.wear || e.missing != slot.id.generation) continue;
        if (!missing) ImGui::SeparatorText("暂不可用");
        missing = true;
        ImGui::TextDisabled("%s · 子网格 %u · %s", equipmentParts[target.part], target.mesh, target.model.c_str());
        ImGui::PushID(&e);
        bool selected = true;
        if (ImGui::Checkbox("##remove", &selected))
            view.binding(slot.id, {target.mesh, target.name}, rule, false);
        ImGui::SameLine();
        ImGui::TextUnformatted(target.name.c_str());
        ImGui::PopID();
    }
    if (!any && !missing) ImGui::TextDisabled("等待可用的形态键");
    ImGui::EndCombo();
}

inline void expressionPage(auto& view) {
    auto& expressions = view.expressions;
    const auto& d = expressions.session->Last();
    using Installation = Expressions::Installation;
    view.pageHeader([&] {
        bool enabled = expressions.enabled;
        if (ImGui::Checkbox("启用自动表情", &enabled)) view.automatic(enabled);
        const auto& style = ImGui::GetStyle();
        if (ImGui::GetContentRegionAvail().x >= ImGui::GetItemRectSize().x + style.ItemSpacing.x +
            ImGui::GetFrameHeight() + style.ItemInnerSpacing.x + ImGui::CalcTextSize("性能统计").x)
            ImGui::SameLine();
        bool measure = expressions.measure;
        if (ImGui::Checkbox("性能统计", &measure)) expressions.post([&expressions, measure] { expressions.measure = measure; });
        constexpr const char* poses[]{"无新帧", "不完整", "不支持", "来源丢失", "身份变化", "外观变化",
                                      "姿态无效", "就绪", "部分有效", "已过期"};
        if (expressions.installation == Installation::CreateFailed) {
            const bool exhausted = expressions.autoRetries == expressions.retrySeconds.size();
            if (exhausted) ui::Line("自动重试已结束，可稍后手动重试。", ui::Tone::Error);
            else if (!d.status) ui::Line("自动重试已暂停，等待符合条件的目标。", ui::Tone::Muted);
            else {
                ImGui::PushTextWrapPos();
                ImGui::TextColored(ui::Color(ui::Tone::Error), "原生采集 Hook 创建失败，%lld 秒后自动重试（%zu/%zu）",
                                    std::chrono::ceil<std::chrono::seconds>(expressions.retryRemaining).count(),
                                    expressions.autoRetries + 1, expressions.retrySeconds.size());
                ImGui::PopTextWrapPos();
            }
            if (d.status && ImGui::Button(exhausted ? "重试安装" : "立即重试"))
                expressions.post([&expressions] { expressions.installation = Installation::Pending; });
        } else if (expressions.installation == Installation::Failed)
            ui::Line("原生采集校验或启用失败，本次游戏中已停止安装。", ui::Tone::Error);
        else if (expressions.installation == Installation::Installing) ImGui::TextUnformatted("正在安装原生采集…");
        else ImGui::TextWrapped("原生姿态 · %s   更新 #%llu", d.status ? poses[int(*d.status)] : "空闲", d.sequence);
    });
    if (expressions.measure && expressions.seconds > 0) {
        const auto mean = [](Expressions::Timing::Clock::duration t, unsigned n) {
            return n ? std::chrono::duration<double, std::micro>(t).count() / n : 0.;
        };
        const auto& t = expressions.last;
        ImGui::Text("轮询 %.1f Hz   求值 %.1f Hz   批写 %.1f Hz", expressions.lastTicks / expressions.seconds,
                    t.samples / expressions.seconds, t.batches / expressions.seconds);
        ImGui::TextWrapped("平均每次 (us)   更新 %.2f   Latest %.2f   几何与语义 %.2f   批写 %.2f",
            mean(expressions.lastUpdates, expressions.lastTicks), mean(t.latest, t.polls),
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
            expressionCombo(view, rule);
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
    size_t chosen{}, eligible{}, controlled{}, restoring{};
    for (const auto& e : expressions.session->Entries()) {
        if (!expressions.slots[e.binding.target.part].id.wear) continue;
        chosen += e.selected;
        eligible += e.selected && expressions.enabled && e.authorized && e.handle && !e.restoring;
        controlled += e.original && !e.restoring;
        restoring += e.restoring;
    }
    ImGui::Text("已选 %zu   可执行 %zu   受控 %zu   待恢复 %zu", chosen, eligible, controlled, restoring);
    if (expressions.error != panel::config::Error::None)
        ui::Line(panel::config::message(expressions.error), ui::Tone::Warning);
}
}
