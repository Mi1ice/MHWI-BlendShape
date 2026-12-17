#pragma once
#include "Style.hpp"
#include "preview.h"
#include "Manual.hpp"
#include "FaceHair.hpp"
#include "ExpressionView.hpp"
#include <imgui_internal.h>
#include <algorithm>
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
    default: return "重载被拒绝，请确认当前装备后重试。";
    }
}

struct View {
    panel::Preview preview;
    Expressions expressions;
    MHWI_EquipmentInfo info{};
    uint64_t wear{}, targetId{};
    cfg::Configuration configuration; // Worker only, including while the GUI lock is released.
    visibility::Filter filter;
    struct VisibilityRow {
        cfg::Identity id;
        bool ready{}, hide{}, saved{}, pending{};
        cfg::Error error{};

        ImGuiID controlId() const {
            // A press must not follow the slot to a different model or wear.
            const uint64_t identity[]{id.file.part, id.target, id.wear, id.generation};
            return ImHashData(identity, sizeof(identity), ImGui::GetID(id.file.model.c_str()));
        }
    };
    std::array<VisibilityRow, MHWI_EQUIPMENT_SLOTS> visibilityRows{};
    visibility::Status installation{};
    visibility::Clock::time_point authorizedUntil{};
    uint64_t authorizationRevision{};
    cfg::Error visibilityError{};
    size_t unsaved{};
    std::optional<cfg::File> failedSave;
    bool draining{};
    enum class Save { Idle, Queued, Writing };
    Save save = Save::Idle;
    std::atomic_bool discardQueued{};
    enum class Close { Idle, Requested, Confirm, Saving, Discarding, Sent };
    Close close = Close::Idle;
    std::vector<uint32_t> counts;
    using Clock = Expressions::Clock;
    struct MemberWeight {
        float value{};
        bool controlled{};
        Clock::time_point due{};
    };
    struct Weight {
        float value{};
        bool mixed{}, waiting{};
        std::vector<MemberWeight> members;
    };
    std::vector<std::optional<Weight>> weights;
    char search[256]{};
    std::vector<uint32_t> filtered, visible, nextVisible;
    bool onlyNonzero{};
    std::optional<uint32_t> editing;
    std::vector<uint32_t> nonzeroRows;
    bool resetScroll{};
    uint32_t status{};
    bool refresh{}; // Equipment tab is open. Worker ticks also observe restores between frames.
    uint32_t part = MHWI_BODY, mesh = panel::allMeshes;
    bool connected = false;
    bool incompatible{};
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

    void filterKeys(bool restart = true) {
        filtered.clear();
        const std::string_view query(search);
        auto include = [&](uint32_t i) {
            if (matchesKey(preview.keys[i].name, query)) filtered.push_back(i);
        };
        if (onlyNonzero) {
            for (auto i : nonzeroRows) include(i);
        } else {
            for (uint32_t i = 0; i < preview.keys.size(); ++i) include(i);
        }
        if (restart) resetScroll = true;
    }

    // Worker only. Resolve sparse configuration and control records against this selection.
    void refreshNonzero(const cfg::Slot& slot) {
        nonzeroRows.clear();
        auto include = [&](uint32_t ordinal, const std::string& name) {
            const auto it = preview.byName.find(name);
            if (it == preview.byName.end()) return;
            const auto& members = preview.keys[it->second].members;
            if (std::ranges::any_of(members, [&](auto member) { return member.mesh == ordinal; }))
                nonzeroRows.push_back(it->second);
        };
        if (slot.ready()) for (const auto& [key, value] : slot.value.equipment.manual)
            if (value != 0) include(key.first, key.second);
        for (const auto& entry : expressions.session->Entries()) {
            const auto& target = entry.binding.target;
            if (entry.original && entry.wear == wear && target.part == part && target.model == info.model_path)
                include(target.mesh, target.name);
        }
        if (editing) nonzeroRows.push_back(*editing);
        std::ranges::sort(nonzeroRows);
        nonzeroRows.erase(std::unique(nonzeroRows.begin(), nonzeroRows.end()), nonzeroRows.end());
        if (expressions.session->HasControl())
            std::stable_partition(nonzeroRows.begin(), nonzeroRows.end(), [&](auto i) { return !controlled(i); });
        filterKeys(false);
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

    cfg::Identity identity() const { return {{part, info.model_path}, targetId, wear, preview.handle}; }

    bool selected(const cfg::Identity& id, uint32_t ordinal) const {
        const auto* slot = configuration.current(id.file.part);
        return slot && slot->id == id && identity() == id && info.generation == id.generation &&
            mesh == ordinal && preview.ordinal == ordinal;
    }

    bool recheck{};
    bool snapshot(MHWI_CharacterSnapshot* live) {
        const bool ok = preview.api.snapshot(live) != 0;
        filter.observe(ok ? live : nullptr, visibility::Clock::now(), configuration);
        return ok;
    }

    template<class Storage, class Hooks>
    void discover(Storage& files, Hooks& hooks) {
        auto read = [this](auto* out) { return snapshot(out); };
        filter.maintain(hooks, false);
        configuration.discover(files, GetTickCount64(), read, [](const auto&) {});
        if (filter.status == visibility::Status::Pending && visibility::requests(configuration).requested()) {
            filter.maintain(hooks, true);
            configuration.recheck(read);
        }
    }

    DWORD delay(bool active) const {
        auto wait = configuration.delay(GetTickCount64(), active, expressions.session->NextRestore());
        using namespace visibility;
        if (filter.disabled || (filter.status != Status::Ready && filter.status != Status::Pending)) return wait;
        if (!requests(configuration).requested()) return (std::min)(wait, discoveryMs);
        if (filter.status == Status::Pending) return 0;
        const auto left = filter.checked + std::chrono::milliseconds(renewalMs) - Clock::now();
        if (left <= Clock::duration::zero()) return 0;
        return (std::min)(wait, static_cast<DWORD>(std::chrono::ceil<std::chrono::milliseconds>(left).count()));
    }

    bool current(const cfg::Identity& id) {
        recheck = true;
        MHWI_CharacterSnapshot live{};
        const auto slot = id.file.part;
        return snapshot(&live) && live.player_address && live.target_id == id.target &&
            live.wear[slot] == id.wear && live.equipment[slot].generation == id.generation &&
            live.equipment[slot].model_path == id.file.model;
    }

    void stale() {
        message("选择已过期，请重新选择目标。", ui::Tone::Warning, 0);
    }

    bool waiting(const panel::Preview::Key& row) const {
        const auto* slot = configuration.current(part);
        if (!slot || !slot->ready() || !row.unique()) return true;
        for (const auto& member : row.members)
            if (slot->waiting({member.mesh, row.name})) return true;
        return false;
    }

    uint64_t sliderGesture{};
    float sliderInput{};

    struct Edit {
        View* view;
        cfg::Identity id;
        uint32_t ordinal, index;
        panel::Preview::Key row;
        float weight;
        bool final;
        uint64_t gesture;

        void operator()(Expressions::Lock& lock) const {
            view->submit(lock, id, ordinal, index, row, weight);
        }
    };

    void edit(uint32_t index, float weight, bool final = false, uint64_t gesture = 0) {
        if (!std::isfinite(weight) || weight < 0 || weight > 1) {
            message("请输入 0 到 1 之间的权重。", ui::Tone::Warning, preview.handle);
            return;
        }
        const auto& row = preview.keys.at(index);
        const auto id = identity();
        // The worker pops before preflight. Only the unstarted tail can still change.
        if (gesture && !final && !expressions.commands.empty()) {
            auto* tail = expressions.commands.back().target<Edit>();
            if (tail && !tail->final && tail->gesture == gesture && tail->id == id &&
                tail->ordinal == mesh && tail->index == index && tail->row == row) {
                tail->weight = weight;
                return;
            }
        }
        expressions.post(Edit{this, id, mesh, index, row, weight, final, gesture});
    }

    void submit(Expressions::Lock& lock, const cfg::Identity& id, uint32_t ordinal, uint32_t index,
                const panel::Preview::Key& row, float weight) {
        auto valid = [&] {
            return selected(id, ordinal) && index < preview.keys.size() && preview.keys[index] == row;
        };
        if (!valid()) { stale(); return; }
        if (controlled(index) || waiting(row)) {
            message(controlled(index) ? "自动控制或待恢复中，无法手动编辑。" : "等待手动基线或唯一键名。",
                    ui::Tone::Warning, id.generation);
            return;
        }
        lock.unlock();
        auto next = configuration.current(id.file.part)->value.equipment;
        std::map<cfg::Key, float> before;
        for (const auto& member : row.members) next.manual[{member.mesh, row.name}] = weight;
        const auto result = configuration.edit(id, std::move(next), [&] {
            std::scoped_lock guard(*lock.mutex());
            if (!valid() || !current(id)) return cfg::Error::Stale;
            if (controlled(index) || waiting(row)) return cfg::Error::Unavailable;
            // A merged row may have different original requests for each mesh.
            const auto& manual = configuration.current(id.file.part)->value.equipment.manual;
            for (const auto& member : row.members) {
                cfg::Key key{member.mesh, row.name};
                if (manual.contains(key)) continue;
                float original{};
                if (!preview.api.weight(id.generation, member.mesh, member.key, &original))
                    return cfg::Error::Unavailable;
                before.emplace(std::move(key), original);
            }
            return groupResult(preview.set(index, weight));
        }, before);
        lock.lock();
        if (result == cfg::Error::None) {
            notice = "";
            if (weights[index]) weights[index]->members.clear();
        } else if (result == cfg::Error::Stale) { configuration.invalidate(); stale(); }
        else message(result == cfg::Error::Rejected ? "运行时拒绝了这次调权。" : cfg::message(result),
                     ui::Tone::Warning, id.generation);
    }

    void saveAll() {
        save = Save::Queued;
        expressions.post([this](Expressions::Lock& lock) {
            lock.unlock();
            configuration.saveAll();
            lock.lock();
            save = Save::Writing; // The worker flushes before the next update.
        });
    }

    void discard() {
        discardQueued = true;
        if (expressions.wake) SetEvent(expressions.wake);
    }

    void hidden() {
        // Losing focus can hide the panel without going through the close dialog.
        if (connected && close != Close::Sent) discard();
        close = Close::Idle;
        hidePreview();
    }

    void automatic(bool on) {
        expressions.post([this, on](Expressions::Lock& lock) {
            if (configuration.automatic() == on) return;
            lock.unlock();
            const auto result = configuration.setAutomatic(on, GetTickCount64(), [&] {
                std::scoped_lock guard(*lock.mutex());
                // A later enable in this same drain cannot cancel this stop.
                expressions.session->Enable(on);
                return cfg::Error::None;
            });
            lock.lock();
            expressions.error = result;
        });
    }

    void hideFaceHair(cfg::Identity id, bool hide) {
        expressions.post([this, id, hide](Expressions::Lock& lock) {
            const auto* slot = configuration.current(id.file.part);
            if (!slot || slot->id != id || !slot->ready()) {
                visibilityError = cfg::Error::Stale;
                return;
            }
            if (slot->value.equipment.hideFaceHair == hide) {
                visibilityError = cfg::Error::None;
                return;
            }
            lock.unlock();
            auto next = slot->value.equipment;
            next.hideFaceHair = hide;
            const auto result = configuration.edit(id, std::move(next), [&] {
                std::scoped_lock guard(*lock.mutex());
                return current(id) ? cfg::Error::None : cfg::Error::Stale;
            });
            // Revoke before waiting for the GUI or the next snapshot. A sibling
            // keeps only its previously verified lifetime.
            if (result == cfg::Error::None && !hide) {
                auto retained = filter.published;
                retained.wear[id.file.part] = 0;
                filter.publish(retained);
            }
            lock.lock();
            visibilityError = result;
        });
    }

    void binding(cfg::Identity id, cfg::Key key, cfg::Rule rule, bool select) {
        const mapping::Target target{id.file.part, key.first, id.file.model, key.second};
        const auto revision = expressions.session->Revision(target);
        expressions.post([this, id, key, rule, select, target, revision](Expressions::Lock& lock) {
            const auto* slot = configuration.current(id.file.part);
            if (!slot || slot->id != id || !slot->ready()) {
                expressions.error = cfg::Error::Stale;
                return;
            }
            const auto& bindings = slot->value.equipment.bindings;
            const auto it = bindings.find(key);
            if (select) {
                mapping::Profile check;
                if (it != bindings.end()) check.Bind({target, it->second});
                const auto result = check.Bind({target, rule});
                if (result != mapping::BindResult::Added) {
                    expressions.error = result == mapping::BindResult::Duplicate ? cfg::Error::None : cfg::Error::Rejected;
                    return;
                }
            } else if (it == bindings.end() || it->second != rule ||
                       expressions.session->Revision(target) != revision) {
                expressions.error = cfg::Error::Stale;
                return;
            }
            lock.unlock();
            auto next = slot->value.equipment;
            if (select) next.bindings.emplace(key, rule);
            else next.bindings.erase(key);
            const auto result = configuration.edit(id, std::move(next), [&] {
                std::scoped_lock guard(*lock.mutex());
                if (!current(id)) return cfg::Error::Stale;
                if (select) {
                    std::vector<std::string> names;
                    uint32_t status{};
                    if (!preview.api.status(id.generation, key.first, &status) || status != MHWI_DATA_LOADED ||
                        !panel::readEquipmentNames(preview.api, id.generation, key.first, names) ||
                        std::ranges::count(names, key.second) != 1) return cfg::Error::Unavailable;
                } else if (!expressions.session->Unbind(target)) return cfg::Error::Stale;
                return cfg::Error::None;
            });
            lock.lock();
            expressions.error = result;
        });
    }

    void reload() {
        expressions.post([this, id = identity(), ordinal = mesh] {
            if (!selected(id, ordinal)) { stale(); return; }
            if (!current(id)) { configuration.invalidate(); stale(); return; }
            const bool all = ordinal == panel::allMeshes;
            auto handle = id.generation;
            bool loaded = false;
            int failure = MHWI_PREVIEW_LOADED;
            const auto end = all ? info.mesh_count : ordinal + 1;
            for (uint32_t i = all ? 0 : ordinal; i < end; ++i) {
                if (all && !counts[i]) continue;
                const int result = all ? preview.api.reload(handle, i) : preview.reload();
                if (result != MHWI_PREVIEW_LOADED) {
                    failure = result;
                    if (result == MHWI_PREVIEW_REJECTED) break;
                    continue;
                }
                // Each successful block replaces the selection handle, even for the same wear.
                loaded = true;
                MHWI_CharacterSnapshot live{};
                const auto& equipment = live.equipment[part];
                if (!snapshot(&live) || !live.player_address || live.target_id != id.target ||
                    live.wear[part] != id.wear || equipment.model_path != id.file.model ||
                    equipment.mesh_count != info.mesh_count || !equipment.generation) {
                    configuration.invalidate();
                    stale();
                    return;
                }
                handle = equipment.generation;
            }
            if (loaded || failure == MHWI_PREVIEW_REJECTED) configuration.invalidate();
            if (loaded && failure != MHWI_PREVIEW_LOADED)
                message("部分子网格已重载，其余子网格未更新。", ui::Tone::Warning, handle);
            else message(reloadMessage(failure), loaded ? ui::Tone::Success : ui::Tone::Warning, handle);
        });
    }

    template<class Capture, class Sample>
    bool update(Expressions::Lock& lock, Capture& capture, Sample& sample, bool available) {
        connected = true;
        auto& session = expressions.session;
        const auto& api = preview.api;
        if (!session) session.emplace(execution::EquipmentApi{
            api.snapshot, api.wear, api.mesh, api.status, api.name, api.weight, api.write});
        Manual manual{api, session, available};
        auto sync = [&] {
            if (recheck) {
                configuration.recheck([this](auto* out) { return snapshot(out); });
                recheck = false;
            }
            if (available) filter.renew(configuration);
            else filter.publish({});
            expressions.enabled = configuration.automatic();
            session->Enable(available && expressions.enabled);
            configuration.apply(manual, GetTickCount64());
            if (!configuration.snapshot()) filter.publish({});
        };
        sync();
        if (save == Save::Writing) save = Save::Idle;
        draining = available;
        if (available) expressions.drain(lock, sync);
        else expressions.commands.clear();
        // A focus loss may follow an explicit Save in the same command batch.
        // Let that version finish once, then undo only the remaining draft.
        if (discardQueued && expressions.commands.empty() && save == Save::Idle) {
            lock.unlock();
            configuration.discardAll();
            lock.lock();
            recheck = true;
            sync();
            discardQueued = false;
        }
        draining = false;
        expressions.catalogue(api, configuration);
        const bool active = expressions.update(capture, sample, GetTickCount64());
        if (available && refresh) refreshPreview();
        configurationError = configuration.diagnostic();
        installation = filter.status;
        authorizedUntil = filter.published.until;
        authorizationRevision = filter.revision.load();
        for (uint32_t i = 0; i < visibilityRows.size(); ++i) {
            auto& row = visibilityRows[i];
            const auto* slot = configuration.current(i);
            if (!slot) { row = {}; continue; }
            if (row.id != slot->id) row.id = slot->id;
            row.ready = slot->ready();
            row.hide = row.ready && slot->value.equipment.hideFaceHair;
            const auto it = configuration.unsaved().find(row.id.file);
            row.pending = it != configuration.unsaved().end();
            row.saved = row.ready && !row.pending && slot->value.original.has_value();
            row.error = row.pending ? it->second.write.error : slot->read.error;
        }
        unsaved = configuration.dirtyCount();
        failedSave.reset();
        for (const auto& [file, item] : configuration.unsaved()) {
            if (item.write.error == cfg::Error::None) continue;
            failedSave = file;
            const auto path = file == cfg::preferences ? "nativePC/plugins/MHWI-BlendShape-Panel.json" : file.model;
            configurationError = path + " 未保存。" + cfg::message(item.write.error);
            break;
        }
        return active;
    }

    void hidePreview() {
        refresh = false;
        editing.reset();
        for (auto i : visible) weights[i].reset();
        visible.clear();
    }

    // Worker only, after writes and restores. A merged row can contain both rates.
    void readVisible(Clock::time_point now) {
        constexpr auto second = std::chrono::seconds(1);
        constexpr auto frame = std::chrono::duration_cast<Clock::duration>(second) / 60;
        const bool hasControl = expressions.session->HasControl();
        for (auto i : visible) {
            const auto& row = preview.keys[i];
            auto& cached = weights[i];
            auto& weight = cached ? *cached : cached.emplace();
            const bool blocked = waiting(row);
            const bool fresh = weight.members.empty() || weight.waiting != blocked;
            weight.waiting = blocked;
            weight.members.resize(row.members.size());
            weight.mixed = false;
            mapping::Target target{};
            if (hasControl) target = {part, 0, info.model_path, row.name};
            for (size_t j = 0; j < row.members.size(); ++j) {
                const auto member = row.members[j];
                auto& item = weight.members[j];
                target.mesh = member.mesh;
                const bool driven = hasControl && expressions.session->Controls(wear, target);
                const bool changed = fresh || driven != item.controlled;
                if (changed || now >= item.due) {
                    if (!preview.api.weight(preview.handle, member.mesh, member.key, &item.value)) {
                        cached.reset();
                        break;
                    }
                    item.controlled = driven;
                    // Keep the 60 Hz phase across frame jitter without replaying missed samples.
                    if (driven && !changed && now - item.due < frame) item.due += frame;
                    else item.due = now + (driven ? frame : second);
                }
                if (!j) weight.value = item.value;
                else weight.mixed |= item.value != weight.value;
            }
        }
    }

    void refreshPreview() {
        const auto* slot = configuration.current(part);
        if (!slot || identity() != slot->id) preview.handle = 0;
        info = slot ? configuration.snapshot()->equipment[part] : MHWI_EquipmentInfo{};
        if (!info.mesh_count) {
            visible.clear();
            weights.clear();
            return;
        }
        targetId = slot->id.target;
        wear = slot->id.wear;
        if (mesh >= info.mesh_count) mesh = panel::allMeshes;
        if (preview.handle != info.generation || preview.ordinal != mesh) {
            visible.clear();
            weights.clear();
            counts.resize(info.mesh_count);
            for (uint32_t i = 0; i < info.mesh_count; ++i) {
                if ((preview.handle == info.generation || preview.loading == info.generation) &&
                    counts[i] != UINT32_MAX) continue;
                if (!preview.api.mesh(info.generation, i, &counts[i])) counts[i] = UINT32_MAX;
            }
            if (!preview.select(info, mesh)) return;
            weights.resize(preview.keys.size());
            editing.reset();
            nonzeroRows.clear();
            filterKeys();
        }
        if (weights.empty()) {
            if (mesh != panel::allMeshes && !preview.api.status(info.generation, mesh, &status)) status = UINT32_MAX;
            return;
        }
        if (onlyNonzero) refreshNonzero(*slot);
        readVisible(Clock::now());
    }

    void rows() {
        nextVisible.clear();
        if (!ImGui::BeginTable("shape-keys", 2, ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_RowBg |
            ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY, ImVec2(0, -1))) {
            hidePreview();
            return;
        }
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
        if (onlyNonzero && editing) {
            const auto it = std::ranges::find(filtered, *editing);
            if (it != filtered.end()) clipper.IncludeItemByIndex(static_cast<int>(it-filtered.begin()));
        }
        editing.reset();
        while (clipper.Step()) for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
            const auto i = filtered[row];
            nextVisible.push_back(i);
            ImGui::PushID(static_cast<int>(i));
            ImGui::TableNextRow(0, rowHeight);
            ImGui::TableSetColumnIndex(0);
            ImGui::AlignTextToFramePadding();
            ui::Line(preview.keys[i].name.c_str());
            ImGui::TableSetColumnIndex(1);
            const bool locked = controlled(i);
            if (locked || (weights[i] && weights[i]->waiting)) {
                ImGui::TextDisabled("%s", locked ? "自动控制 / 待恢复" : "等待基线 / 唯一键名");
                if (weights[i]) {
                    ImGui::SameLine();
                    if (weights[i]->mixed) ImGui::TextDisabled("多值");
                    else ImGui::Text("%.4f", weights[i]->value);
                }
            } else if (weights[i]) {
                // Worker readback can lag behind a drag, even when it returns to its starting value.
                const auto slider = ImGui::GetID("##slider");
                float value = ImGui::GetActiveID() == slider ? sliderInput : weights[i]->value;
                const bool mixed = weights[i]->mixed;
                ImGui::SetNextItemWidth(beside ? width - field - ImGui::GetStyle().ItemInnerSpacing.x : width);
                bool changed = ImGui::SliderFloat("##slider", &value, 0, 1, mixed ? "多值" : "", ImGuiSliderFlags_AlwaysClamp |
                    ImGuiSliderFlags_NoRoundToFormat | ImGuiSliderFlags_NoInput);
                if (!changed && mixed && ImGui::IsItemClicked() && ImGui::IsItemActive()) {
                    changed = true;
                }
                if (ImGui::IsItemActivated()) ++sliderGesture;
                if (ImGui::IsItemActive()) { sliderInput = value; editing = i; }
                const bool dragging = ImGui::IsItemActive() && ImGui::GetCurrentContext()->ActiveIdSource == ImGuiInputSource_Mouse;
                if (changed) edit(i, value, false, dragging ? sliderGesture : 0);
                value = weights[i]->value;
                if (beside) ImGui::SameLine(0, ImGui::GetStyle().ItemInnerSpacing.x);
                ImGui::SetNextItemWidth(beside ? field : width);
                ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, mixed);
                if (ImGui::InputFloat("##weight", &value, 0, 0, "%.7g", ImGuiInputTextFlags_EnterReturnsTrue))
                    edit(i, value, true);
                if (ImGui::IsItemActive()) editing = i;
                ImGui::PopItemFlag();
            } else ui::Line("等待读取", ui::Tone::Muted);
            ImGui::PopID();
        }
        ImGui::PopID();
        ImGui::PopID();
        ImGui::EndTable();
        // Display groups can reorder keys. Keep the sparse readback list in index order.
        if (onlyNonzero) std::ranges::sort(nextVisible);
        for (auto i : visible)
            if (!std::ranges::binary_search(nextVisible, i)) weights[i].reset();
        visible.swap(nextVisible);
    }

    bool closeDialog(bool requested, bool escape) {
        constexpr auto title = "关闭面板";
        if (close == Close::Idle && (requested || escape)) close = Close::Requested;
        if (close == Close::Requested) {
            // A popped command may still be validating outside the GUI mutex.
            if (draining || !expressions.commands.empty() || save != Save::Idle) return false;
            if (!unsaved) {
                close = Close::Sent;
                return true;
            }
            close = Close::Confirm;
            escape = false;
        }
        const bool prompt = close == Close::Confirm || close == Close::Saving || close == Close::Discarding;
        if (prompt && !ImGui::IsPopupOpen(title)) ImGui::OpenPopup(title);
        if (!ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return false;

        const bool busy = save != Save::Idle || discardQueued;
        if ((close == Close::Saving || close == Close::Discarding) && !busy && unsaved) close = Close::Confirm;
        // A background retry after an error may finish after the close attempt failed.
        bool cancel = escape || !prompt || (!unsaved && close == Close::Confirm);
        bool hide = !unsaved;
        if (!cancel && !hide) {
            ImGui::Text("有 %zu 件装备的配置尚未保存。", unsaved);
            if (busy) ImGui::TextDisabled("%s", discardQueued ? "正在恢复…" : "正在保存…");
            else if (failedSave && *failedSave != cfg::preferences) {
                ImGui::PushTextWrapPos(ImGui::GetFontSize() * 24);
                ImGui::TextUnformatted(configurationError.c_str());
                ImGui::PopTextWrapPos();
            }
            ImGui::BeginDisabled(busy);
            if (ImGui::Button("保存并关闭")) {
                saveAll();
                close = Close::Saving;
            }
            ImGui::SameLine();
            if (ImGui::Button("放弃修改并关闭")) {
                discard();
                close = Close::Discarding;
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            cancel = ImGui::Button("取消");
        }
        if (cancel || hide) {
            close = cancel ? Close::Idle : Close::Sent;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
        return hide && !cancel;
    }

    void pageHeader(auto content) {
        const auto& style = ImGui::GetStyle();
        const float width = (std::max)(ImGui::CalcTextSize("保存配置").x + 2 * style.FramePadding.x,
                                       ImGui::CalcTextSize("未保存（12）").x);
        ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(style.ItemSpacing.x * .5f, 0));
        if (ImGui::BeginTable("page-header", 2, ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("content", ImGuiTableColumnFlags_WidthStretch, 1.f);
            ImGui::TableSetupColumn("save", ImGuiTableColumnFlags_WidthFixed, width);
            ImGui::TableNextColumn();
            content();
            ImGui::TableNextColumn();
            ImGui::BeginDisabled(!unsaved || save != Save::Idle);
            if (ImGui::Button("保存配置", {width, 0})) saveAll();
            ImGui::EndDisabled();
            ImGui::Text("未保存（%zu）", unsaved);
            ImGui::EndTable();
        }
        ImGui::PopStyleVar();
    }

    void draw() {
        if (!connected) {
            ui::Line(incompatible ? "缺少必要接口，请更新 MHWI-BlendShape Runtime。" :
                     "等待装备形态键运行时。", ui::Tone::Warning);
            return;
        }
        if (!configurationError.empty()) ui::Line(configurationError.c_str(), ui::Tone::Warning);
        if (failedSave == cfg::preferences && ImGui::Button("重试保存全局偏好"))
            expressions.post([this] { configuration.retryPreference(); });
        if (!ImGui::BeginTabBar("panel-tabs")) { hidePreview(); return; }
        if (ImGui::BeginTabItem("装备形态键")) {
            equipment();
            refresh = true;
            ImGui::EndTabItem();
        } else hidePreview();
        if (ImGui::BeginTabItem("自动表情")) {
            expressionPage(*this);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("脸发显隐")) {
            visibilityPage();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
        if ((refresh || expressions.enumerate) && expressions.wake) SetEvent(expressions.wake);
    }

    void visibilityPage() {
        using visibility::Status;
        bool any{}, requested{};
        for (const auto& row : visibilityRows) {
            any |= row.id.wear != 0;
            requested |= row.hide;
        }
        pageHeader([&] {
            ImGui::TextWrapped("合并请求：%s    当前授权：%s", requested ? "隐藏" : "无",
                        !filter.disabled && authorizationRevision == filter.revision &&
                        visibility::Clock::now() < authorizedUntil ? "有效" : "无");
            switch (installation) {
            case Status::Pending: ui::Line("首次请求时安装显隐。", ui::Tone::Muted); break;
            case Status::Ready: ui::Line("显隐已安装。授权不代表实际画面。"); break;
            case Status::Legacy: ui::Line("检测到旧版 FaceHairToggle.dll，请退出游戏并移至加载目录外。", ui::Tone::Warning); break;
            case Status::Unsupported: ui::Line("当前游戏版本不支持显隐。", ui::Tone::Warning); break;
            case Status::Conflict: ui::Line("绘制入口冲突，内置显隐已停用。", ui::Tone::Warning); break;
            case Status::Failed: ui::Line("安装失败，内置显隐已停用。", ui::Tone::Warning); break;
            case Status::Unsafe: ui::Line("入口或保护未能安全恢复，已驻留透传。请重启游戏。", ui::Tone::Warning); break;
            }
        });
        if (visibilityError != cfg::Error::None) ui::Line(cfg::message(visibilityError), ui::Tone::Warning);
        if (!any) ui::Line("没有有效穿戴。", ui::Tone::Muted);
        for (const auto& row : visibilityRows) {
            if (!row.id.wear) continue;
            ImGui::PushOverrideID(row.controlId());
            ImGui::SeparatorText(equipmentParts[row.id.file.part]);
            ImGui::TextWrapped("%s", row.id.file.model.c_str());
            bool hide = row.hide;
            ImGui::BeginDisabled(!row.ready);
            if (ImGui::Checkbox("隐藏基础脸、头发和眼部反光", &hide)) hideFaceHair(row.id, hide);
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::TextDisabled("%s", !row.ready ? "配置不可用" : row.pending ? "未保存" :
                                row.saved ? "已保存" : "默认值");
            if (row.error != cfg::Error::None) ui::Line(cfg::message(row.error), ui::Tone::Warning);
            ImGui::PopID();
        }
    }

    void equipment() {
        const float comboWidth = ImGui::CalcItemWidth();
        pageHeader([&] {
            const float available = ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize("装备部位").x -
                                    ImGui::GetStyle().ItemInnerSpacing.x;
            ImGui::SetNextItemWidth(std::clamp(available, 1.f, comboWidth));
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
            ui::Line(info.model_path[0] ? info.model_path : "此部位没有可枚举的装备。", ui::Tone::Muted);
        });
        // Stale writes refer to the previous selection, even if the new gear has no keys.
        if (*notice && !noticeHandle) ImGui::TextWrapped("%s", notice);
        if (!info.model_path[0]) return;
        if (!info.mesh_count) { ui::Line("没有 LOD 0 子网格。"); return; }
        if (mesh >= info.mesh_count) mesh = panel::allMeshes;
        const bool all = mesh == panel::allMeshes;
        if (ImGui::BeginCombo("LOD 0 子网格", all ? "全部子网格" : std::to_string(mesh).c_str())) {
            if (ImGui::Selectable("全部子网格", all)) { mesh = panel::allMeshes; notice = ""; }
            for (uint32_t i = 0; i < info.mesh_count; ++i) {
                const std::string label = std::to_string(i) + (counts[i] == UINT32_MAX ?
                    "   (待查询)" : "   (" + std::to_string(counts[i]) + " 个键)");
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
        if (ImGui::Button("重载形态键")) reload();
        const float gap = ImGui::GetStyle().ItemSpacing.x;
        const float checkWidth = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x + ImGui::CalcTextSize("只显示非0").x;
        const float searchWidth = (std::min)(width * .37f, ImGui::GetFontSize() * 20);
        if (width >= ImGui::GetItemRectSize().x + checkWidth + 2*gap + ImGui::GetFontSize()*5)
            ImGui::SameLine(0, (std::max)(gap, width - ImGui::GetItemRectSize().x - checkWidth - gap - searchWidth));
        if (ImGui::Checkbox("只显示非0", &onlyNonzero)) {
            nonzeroRows.clear();
            filterKeys();
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-1);
        if (ImGui::InputTextWithHint("##key-search", "搜索形态键", search, sizeof(search))) filterKeys();
        if (*notice && noticeHandle) { ImGui::PushStyleColor(ImGuiCol_Text, ui::Color(tone)); ImGui::TextWrapped("%s", notice); ImGui::PopStyleColor(); }
        if (filtered.empty()) { hidePreview(); ui::Line("没有匹配的形态键。", ui::Tone::Muted); }
        else rows();
    }
};
}
