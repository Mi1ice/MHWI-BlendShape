#pragma once
#include "Expressions.hpp"
#include "Style.hpp"
#include <string_view>

namespace morphgui {
inline constexpr const char* equipmentParts[]{"身体", "腕部", "腰部", "头部", "腿部"};
inline constexpr const char* expressionNames[]{"左眼闭合", "右眼闭合", "下颌张开", "嘴唇分离", "完整张嘴"};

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
    const auto fold = [](char c) { return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c; };
    bool any = false;
    for (uint32_t part = 0; part < state.slots.size(); ++part) {
        auto& slot = state.slots[part];
        if (!slot.handle) continue;
        for (uint32_t mesh = 0; mesh < slot.meshes.size(); ++mesh) {
            ImGui::PushID(static_cast<int>(part));
            ImGui::PushID(static_cast<int>(mesh));
            ImGui::PushID(reinterpret_cast<void*>(static_cast<uintptr_t>(slot.wear)));
            bool heading = true;
            bool allowed = slot.allows(slot.wear, mesh);
            for (const auto& name : slot.meshes[mesh]) {
                if (!query.empty() && std::search(name.begin(), name.end(), query.begin(), query.end(),
                    [&](char a, char b) { return fold(a) == fold(b); }) == name.end()) continue;
                if (heading) {
                    ImGui::SeparatorText((std::string(equipmentParts[part]) + " · 子网格 " + std::to_string(mesh)).c_str());
                    ImGui::TextDisabled("%s", slot.model.c_str());
                    if (ImGui::Checkbox("确认此网格仅用形态键驱动局部表情", &allowed))
                        state.post([&slot, mesh, allowed] {
                            if (allowed) slot.confirmed.push_back(mesh);
                            else std::erase(slot.confirmed, mesh);
                        });
                    heading = false;
                    any = true;
                }
                const mapping::Target target{part, mesh, slot.model, name};
                const auto it = std::ranges::find_if(entries, [&](const auto& e) {
                    return e.selected && e.binding.target == target;
                });
                bool selected = it != entries.end();
                const bool other = selected && it->binding.rule != rule;
                ImGui::BeginDisabled(other || (!selected && !allowed));
                ImGui::PushID(name.c_str());
                if (ImGui::Checkbox("##bound", &selected))
                    state.post([&state, target, rule, selected] {
                        if (selected) state.session->Bind({target, rule});
                        else state.session->Unbind(target);
                    });
                ImGui::SameLine();
                ImGui::TextUnformatted(name.c_str());
                if (other) { ImGui::SameLine(); ImGui::TextDisabled("已绑定%s", expressionNames[int(it->binding.rule)]); }
                ImGui::PopID();
                ImGui::EndDisabled();
            }
            ImGui::PopID();
            ImGui::PopID();
            ImGui::PopID();
        }
    }
    if (!any) ImGui::TextDisabled("等待可用的形态键");
    ImGui::EndCombo();
}

inline void expressionTargets(Expressions& state) {
    if (state.session->Entries().empty()) return;
    ImGui::SeparatorText("绑定目标");
    for (const auto& e : state.session->Entries()) {
        const auto& b = e.binding;
        const auto& key = b.target;
        ImGui::PushID(key.model.c_str());
        ImGui::PushID(static_cast<int>(key.mesh));
        ImGui::PushID(key.name.c_str());
        ImGui::Text("%s · %s / %u", expressionNames[int(b.rule)], equipmentParts[key.part], key.mesh);
        ImGui::SameLine();
        ui::Line(key.name.c_str());
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s\n%s", key.model.c_str(), key.name.c_str());
        if (e.selected) {
            if (ImGui::SmallButton("解绑"))
                state.post([&state, key] { state.session->Unbind(key); });
            ImGui::SameLine();
            float peak = static_cast<float>(b.peak);
            ImGui::SetNextItemWidth(86);
            if (ImGui::InputFloat("峰值", &peak, 0, 0, "%.6g", ImGuiInputTextFlags_EnterReturnsTrue) &&
                peak > 0 && peak <= 1 && peak != static_cast<float>(b.peak)) {
                state.post([&state, key, rule = b.rule, peak] {
                    if (state.session->Unbind(key)) state.session->Bind({key, rule, peak});
                });
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("输入大于 0 且不超过 1 的峰值，回车确认");
            ImGui::SameLine();
        }
        if (e.restoring) ImGui::TextColored(ui::Color(ui::Tone::Warning), "%s",
            !e.handle ? "待恢复 · 等待目标" : e.writeFailed ? "待恢复 · 写入失败" : "待恢复");
        else if (!state.enabled) ImGui::TextDisabled("已关闭");
        else if (!e.handle) ImGui::TextDisabled("目标不可用");
        else if (!e.active) ImGui::TextDisabled("请在列表确认网格用途");
        else if (e.readFailed || e.writeFailed)
            ImGui::TextColored(ui::Color(ui::Tone::Warning), "%s · %s", e.readFailed ? "原值读取失败" : "写入失败",
                               e.original ? "仍受控" : "未接管");
        else ImGui::TextUnformatted(e.original ? "自动控制" : "等待有效姿态");
        if (e.mapped.status == semantic::Status::Valid) {
            ImGui::SameLine();
            ImGui::Text("映射 %.4f", e.mapped.weight);
        }
        ImGui::PopID();
        ImGui::PopID();
        ImGui::PopID();
    }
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
        const semantic::Signal signals[]{s.blinkLeft, s.blinkRight, s.jawOpen, s.lipOpen};
        constexpr const char* states[]{"未请求", "不支持", "不可用", "无效"};
        for (int i = 0; i < int(std::size(expressionNames)); ++i) {
            ImGui::PushID(i);
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(expressionNames[i]);
            ImGui::TableSetColumnIndex(1);
            expressionCombo(state, static_cast<mapping::Rule>(i));
            ImGui::TableSetColumnIndex(2);
            if (i == int(mapping::Rule::MouthOpen)) ImGui::TextDisabled("两者取小");
            else if (signals[i].status == semantic::Status::Valid) ImGui::Text("%.4f", signals[i].value);
            else ImGui::TextDisabled("%s", states[int(signals[i].status)]);
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if (ImGui::TreeNode("几何测量")) {
        auto field = [](const char* label, const auto& m) {
            if (m.status == facial_expression::geometry::Status::Valid) ImGui::Text("%s  %.3f", label, m.value);
            else ImGui::TextDisabled("%s  —", label);
        };
        field("左眼平均睑隙 mm", d.eyes.left.meanMm);
        field("右眼平均睑隙 mm", d.eyes.right.meanMm);
        field("齿间距 mm", d.mouth.toothGapMm);
        field("开颌角度", d.mouth.jawPitchDeg);
        field("中央唇隙 mm", d.mouth.centralLipGapMm);
        ImGui::TreePop();
    }
    expressionTargets(state);
}
}
