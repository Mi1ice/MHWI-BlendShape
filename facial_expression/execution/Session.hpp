#pragma once
#include "../mapping/Mapping.hpp"
#include "../../runtime/include/equipment_api.h"

namespace facial_expression::execution {

// The host resolves these SDK exports before starting its single update worker.
struct EquipmentApi {
    decltype(&MHWI_EquipmentAt) at;
    decltype(&MHWI_EquipmentWear) wear;
    decltype(&MHWI_EquipmentMesh) mesh;
    decltype(&MHWI_EquipmentMeshStatus) status;
    decltype(&MHWI_EquipmentKeyName) name;
    decltype(&MHWI_GetEquipmentKeyWeight) weight;
    decltype(&MHWI_SetEquipmentKeys) write;
};

class Session {
    struct Entry {
        mapping::Binding binding;
        bool selected = true, active{}, restoring{};
        uint64_t wear{}, handle{}, missing{};
        uint32_t key{};
        std::optional<float> original;
        float applied = -1;

        void Stop() { if (original) restoring = true; }
        void Release() {
            original.reset();
            restoring = false;
            applied = -1;
        }
    };
    struct Mesh {
        uint32_t ordinal;
        std::vector<std::string> names;
        bool complete{}, attempted{};
    };
    struct Slot {
        uint64_t handle{}, wear{};
        std::vector<Mesh> meshes;
        bool isolate{};
    };
    struct Pending {
        Entry* entry;
        MHWI_EquipmentWrite write;
        float original;
    };

    EquipmentApi api;
    std::array<Slot, MHWI_EQUIPMENT_SLOTS> slots{};
    std::vector<Entry> entries;
    std::vector<Pending> pending;
    std::vector<MHWI_EquipmentWrite> writes;
    semantic::Request request{};
    semantic::GeometryRequest need{};
    bool enabled{}, dirty{}, hasSource{};
    uint64_t seen{};
    native::FaceIdentity source{};
    native::AppearanceContext appearance{};

    auto Find(const mapping::Target& target) {
        return std::find_if(entries.begin(), entries.end(),
            [&](const Entry& e) { return e.binding.target == target; });
    }

    bool ReadMesh(const Slot& slot, Mesh& mesh) const {
        uint32_t status{}, count{};
        if (!api.status(slot.handle, mesh.ordinal, &status) || status != MHWI_DATA_LOADED ||
            !api.mesh(slot.handle, mesh.ordinal, &count)) return false;
        mesh.names.clear();
        for (uint32_t key = 0; key < count; ++key) {
            const auto bytes = api.name(slot.handle, mesh.ordinal, key, nullptr, 0);
            if (!bytes) return false;
            std::string name(bytes, '\0');
            if (api.name(slot.handle, mesh.ordinal, key, name.data(), bytes) != bytes) return false;
            name.pop_back();
            mesh.names.push_back(std::move(name));
        }
        return api.wear(slot.handle) == slot.wear;
    }

    // A failed query cannot establish that a previous owner disappeared.
    void Resolve(Entry& e, Slot& slot, const MHWI_EquipmentInfo& info) {
        if (!slot.wear) { e.handle = 0; return; }
        if (e.handle == slot.handle || e.missing == slot.handle) return;
        e.handle = 0;
        e.applied = -1;
        if (e.wear != slot.wear) e.Release();
        e.wear = slot.wear;
        const auto& target = e.binding.target;
        if (target.model != info.model_path || target.mesh >= info.mesh_count) {
            e.missing = slot.handle;
            e.Release();
            return;
        }
        auto it = std::find_if(slot.meshes.begin(), slot.meshes.end(),
            [&](const Mesh& m) { return m.ordinal == target.mesh; });
        if (it == slot.meshes.end()) {
            slot.meshes.push_back({target.mesh, {}});
            it = slot.meshes.end() - 1;
        }
        if (!it->attempted && !it->complete) {
            it->attempted = true;
            it->complete = ReadMesh(slot, *it);
        }
        if (!it->complete) return;
        const auto& names = it->names;
        const auto key = std::find(names.begin(), names.end(), target.name);
        if (key == names.end()) { e.missing = slot.handle; e.Release(); return; }
        if (std::find(key + 1, names.end(), target.name) != names.end()) return;
        e.key = static_cast<uint32_t>(key - names.begin());
        e.handle = slot.handle;
    }

    template<class Eligible>
    bool Refresh(Eligible& eligible) {
        bool any = false;
        std::array<bool, MHWI_EQUIPMENT_SLOTS> checked{};
        std::array<MHWI_EquipmentInfo, MHWI_EQUIPMENT_SLOTS> info{};
        for (auto& e : entries) {
            const auto& target = e.binding.target;
            auto& slot = slots[target.part];
            auto& current = info[target.part];
            if (!checked[target.part]) {
                checked[target.part] = true;
                if (!api.at(target.part, &current)) slot = {};
                else if (slot.handle != current.generation || !slot.wear)
                    slot = {current.generation, api.wear(current.generation), {}};
                for (auto& mesh : slot.meshes) mesh.attempted = false;
            }
            Resolve(e, slot, current);
            const bool allowed = enabled && e.selected && e.handle && eligible(target, e.wear, e.handle);
            if (!allowed) e.Stop();
            const bool active = allowed && !e.restoring;
            dirty |= active != e.active;
            e.active = active;
            any |= active;
        }
        if (dirty) {
            mapping::Profile active;
            for (const auto& e : entries) if (e.active) active.Bind(e.binding);
            request = active.RequiredSignals();
            need = semantic::RequiredGeometry(request);
            dirty = false;
        }
        return any;
    }

    static void Accept(const Pending& p) {
        auto& e = *p.entry;
        if (e.restoring) e.Release();
        else {
            e.original = p.original;
            e.applied = p.write.weight;
        }
    }

    void Submit() {
        // Split a rejected slot on the next fresh sample. NoUpdate may
        // carry restores, but never a retry of an ordinary drive.
        for (uint32_t part = 0; part < slots.size(); ++part) {
            if (!slots[part].isolate) continue;
            bool failed = false;
            const auto removed = std::erase_if(pending, [&](const Pending& p) {
                if (p.entry->binding.target.part != part) return false;
                if (api.write(&p.write, 1, nullptr) == MHWI_GROUP_ACCEPTED) Accept(p);
                else failed = true;
                return true;
            });
            if (removed) slots[part].isolate = failed;
        }
        while (!pending.empty()) {
            writes.clear();
            for (const auto& p : pending) writes.push_back(p.write);
            uint32_t part = MHWI_EQUIPMENT_SLOTS;
            const int result = api.write(writes.data(), static_cast<uint32_t>(writes.size()), &part);
            if (result == MHWI_GROUP_ACCEPTED) {
                for (const auto& p : pending) Accept(p);
                return;
            }
            if (part >= slots.size()) return;
            const auto removed = std::erase_if(pending, [&](const Pending& p) {
                if (p.entry->binding.target.part != part) return false;
                if (result == MHWI_GROUP_STALE) p.entry->handle = 0;
                return true;
            });
            if (!removed) return;
            slots[part].isolate = result == MHWI_GROUP_REJECTED && removed > 1;
        }
    }

    void Apply(const semantic::Signals* signals) {
        bool changed = false;
        for (auto& e : entries) {
            if (!e.handle) continue;
            const auto mesh = e.binding.target.mesh;
            float value{};
            if (signals && e.active) {
                const auto result = mapping::Evaluate(e.binding, *signals);
                if (result.status == semantic::Status::Valid) value = static_cast<float>(result.weight);
                else {
                    e.Stop();
                    if (!e.restoring) continue;
                }
            } else if (!e.restoring) continue;
            float original{};
            if (e.original) original = *e.original;
            else if (!api.weight(e.handle, mesh, e.key, &original)) continue;
            if (e.restoring) value = original;
            changed |= e.restoring || e.applied != value;
            pending.push_back({&e, {e.handle, mesh, e.key, value}, original});
        }
        if (changed) Submit();
        pending.clear();
        std::erase_if(entries, [](const Entry& e) { return !e.selected && !e.original; });
        if (!HasControl()) hasSource = false;
    }

    void StopAll() {
        for (auto& e : entries) e.Stop();
        hasSource = false;
    }

public:
    explicit Session(EquipmentApi equipment) : api(equipment) {}
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    mapping::BindResult Bind(mapping::Binding binding) {
        auto it = Find(binding.target);
        mapping::Profile check;
        if (it != entries.end() && it->selected) check.Bind(it->binding);
        const auto result = check.Bind(binding);
        if (result == mapping::BindResult::Added) {
            if (it == entries.end()) entries.push_back({std::move(binding)});
            else {
                it->selected = true;
                it->binding = std::move(binding);
            }
            dirty = true;
        }
        return result;
    }

    bool Unbind(const mapping::Target& target) {
        auto it = Find(target);
        if (it == entries.end() || !it->selected) return false;
        if (it->original) {
            it->selected = false;
            it->Stop();
        } else entries.erase(it);
        dirty = true;
        return true;
    }

    void Enable(bool on) {
        enabled = on;
        if (!on) StopAll();
    }

    bool Controls(uint64_t wear, const mapping::Target& target) const {
        return std::any_of(entries.begin(), entries.end(), [&](const Entry& e) {
            return e.original && e.wear == wear && e.binding.target == target;
        });
    }

    bool HasControl() const {
        return std::any_of(entries.begin(), entries.end(), [](const Entry& e) { return e.original.has_value(); });
    }

    // One capture instance per session. The caller owns the PoseUpdate scratch
    // and supplies the current mesh eligibility, independent of the key name.
    template<class Capture, class PoseUpdate, class Eligible>
    void Update(Capture& capture, PoseUpdate& update, Eligible&& eligible) {
        if (entries.empty() || (!enabled && !HasControl())) return;
        if (!Refresh(eligible)) return Apply(nullptr);
        using native::PoseStatus;
        update.frame.sequence = 0;
        const auto status = capture.Latest(seen, update);
        const auto& sample = update.frame;
        const bool fresh = sample.sequence > seen;
        seen = std::max(seen, sample.sequence);
        if (status == PoseStatus::NoUpdate) return Apply(nullptr);
        if ((status != PoseStatus::Ready && status != PoseStatus::Partial) ||
            (hasSource && (source != sample.source || appearance != sample.appearance))) {
            StopAll();
            return Apply(nullptr);
        }
        if (!fresh) return Apply(nullptr);
        source = sample.source;
        appearance = sample.appearance;
        hasSource = true;
        const auto signals = semantic::Evaluate(request, geometry::EvaluateMouth(update.standard, need.mouth),
                                               geometry::EvaluateEyes(update.standard, need.eyes));
        Apply(&signals);
    }
};

} // namespace facial_expression::execution
