#pragma once
#include "../mapping/Mapping.hpp"
#include "../../runtime/include/equipment_api.h"
#include <chrono>

namespace facial_expression::execution {

// The host resolves these SDK exports before starting its single update worker.
struct EquipmentApi {
    decltype(&MHWI_GetCharacterSnapshot) snapshot;
    decltype(&MHWI_EquipmentWear) wear;
    decltype(&MHWI_EquipmentMesh) mesh;
    decltype(&MHWI_EquipmentMeshStatus) status;
    decltype(&MHWI_EquipmentKeyName) name;
    decltype(&MHWI_GetEquipmentKeyWeight) weight;
    decltype(&MHWI_SetEquipmentKeys) write;
};

struct Diagnostics {
    std::optional<native::PoseStatus> status;
    uint64_t sequence{};
    geometry::EyeMeasurements eyes{};
    geometry::MouthMeasurements mouth{};
    semantic::Signals signals{};
};

struct Timing {
    using Clock = std::chrono::steady_clock;
    Clock::duration latest{}, evaluate{}, submit{};
    unsigned polls{}, samples{}, batches{};
};

class Session {
    struct Entry {
        mapping::Binding binding;
        bool selected = true, active{}, restoring{};
        uint64_t wear{}, handle{}, missing{};
        uint32_t key{};
        std::optional<float> original;
        float applied = -1;
        mapping::Result mapped{};
        bool readFailed{}, writeFailed{}, authorized{true};
        bool attempted{};
        unsigned failures{};
        uint64_t retryAt{}, revision{};

        void Stop() { if (original) restoring = true; }
        void Release() {
            original.reset();
            restoring = false;
            failures = 0;
            retryAt = 0;
            applied = -1;
            readFailed = writeFailed = false;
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
        int64_t since{};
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
    uint64_t seen{}, now{}, revision{};
    bool verified{};
    native::Selection owner{};
    native::FaceIdentity source{};
    native::AppearanceContext appearance{};
    Diagnostics diagnostics{};
    Timing* timing{};

    auto Start() const { return timing ? Timing::Clock::now() : Timing::Clock::time_point{}; }

    int Write(const MHWI_EquipmentWrite* batch, uint32_t count, uint32_t* part) {
        const auto begin = Start();
        const int result = api.write(batch, count, part);
        if (timing) {
            timing->submit += Timing::Clock::now() - begin;
            ++timing->batches;
        }
        return result;
    }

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

    bool Refresh() {
        std::array<bool, MHWI_EQUIPMENT_SLOTS> checked{};
        MHWI_CharacterSnapshot snapshot{};
        if (api.snapshot && api.snapshot(&snapshot)) {
            const native::Selection current{snapshot.target_id, snapshot.player_address};
            if (current != owner) {
                owner = current;
                hasSource = false;
                slots = {};
                for (auto& e : entries) {
                    e.Release();
                    e.handle = e.wear = e.missing = 0;
                    e.mapped = {};
                }
                dirty = true;
            }
        } else {
            // A failed query cannot retire the last owner's pending restores.
            snapshot = {};
            StopAll();
        }
        for (auto& e : entries) {
            const auto& target = e.binding.target;
            auto& slot = slots[target.part];
            const auto& current = snapshot.equipment[target.part];
            if (!checked[target.part]) {
                checked[target.part] = true;
                const auto wear = snapshot.wear[target.part];
                if (!wear) slot = {};
                else if (slot.handle != current.generation || slot.wear != wear)
                    slot = {current.generation, wear, {}};
                for (auto& mesh : slot.meshes) mesh.attempted = false;
            }
            Resolve(e, slot, current);
        }
        return Activate();
    }

    bool Activate() {
        bool any = false;
        for (auto& e : entries) {
            const bool allowed = enabled && e.selected && e.authorized && e.handle;
            if (!allowed) e.Stop();
            const bool active = allowed && !e.restoring;
            if (!active || !e.active) e.mapped = {};
            dirty |= active != e.active;
            e.active = active;
            any |= active;
        }
        if (dirty) {
            diagnostics = {};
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
        e.writeFailed = false;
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
                if (Write(&p.write, 1, nullptr) == MHWI_GROUP_ACCEPTED) Accept(p);
                else failed = true;
                return true;
            });
            if (removed) slots[part].isolate = failed;
        }
        while (!pending.empty()) {
            writes.clear();
            for (const auto& p : pending) writes.push_back(p.write);
            uint32_t part = MHWI_EQUIPMENT_SLOTS;
            const int result = Write(writes.data(), static_cast<uint32_t>(writes.size()), &part);
            if (result == MHWI_GROUP_ACCEPTED) {
                for (const auto& p : pending) Accept(p);
                return;
            }
            if (part >= slots.size()) return;
            const auto removed = std::erase_if(pending, [&](const Pending& p) {
                if (p.entry->binding.target.part != part) return false;
                if (result == MHWI_GROUP_STALE && !verified) p.entry->handle = 0;
                return true;
            });
            if (!removed) return;
            slots[part].isolate = result == MHWI_GROUP_REJECTED && removed > 1;
        }
    }

    void Apply(const semantic::Signals* signals, int64_t sampleTicks = 0) {
        bool changed = false;
        for (auto& e : entries) {
            if (!e.handle || (e.restoring && (e.attempted || now < e.retryAt))) continue;
            if (signals && e.active && !e.restoring &&
                sampleTicks < slots[e.binding.target.part].since) continue;
            const auto mesh = e.binding.target.mesh;
            float value{};
            if (signals && e.active) {
                e.readFailed = e.writeFailed = false;
                e.mapped = mapping::Evaluate(e.binding, *signals);
                if (e.mapped.status == semantic::Status::Valid) value = static_cast<float>(e.mapped.weight);
                else {
                    e.Stop();
                    if (!e.restoring) continue;
                }
            } else if (!e.restoring) continue;
            float original{};
            if (e.original) original = *e.original;
            else {
                e.readFailed = !api.weight(e.handle, mesh, e.key, &original);
                if (e.readFailed) continue;
            }
            if (e.restoring) {
                value = original;
                e.attempted = true;
            }
            changed |= e.restoring || e.applied != value;
            pending.push_back({&e, {e.handle, mesh, e.key, value}, original});
        }
        if (changed) {
            for (const auto& p : pending) p.entry->writeFailed = true;
            Submit();
        }
        pending.clear();
        std::erase_if(entries, [](const Entry& e) { return !e.selected && !e.original; });
        if (!HasControl()) hasSource = false;
    }

    void StopAll() {
        for (auto& e : entries) {
            e.Stop();
            e.mapped = {};
        }
        hasSource = false;
    }

public:
    explicit Session(EquipmentApi equipment) : api(equipment) {}
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    auto Entries() const { return std::span<const Entry>(entries); }
    const Diagnostics& Last() const { return diagnostics; }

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
                it->mapped = {};
            }
            dirty = true;
        }
        return result;
    }

    uint64_t Revision(const mapping::Target& target) {
        const auto it = Find(target);
        return it != entries.end() && it->selected ? it->revision : 0;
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

    // Panel discovery precedes manual baselines. Unknown identity suspends
    // writes but cannot retire a control record.
    void Select(const MHWI_CharacterSnapshot* snapshot, int64_t ticks) {
        verified = snapshot != nullptr;
        if (!snapshot) {
            StopAll();
            for (auto& e : entries) {
                e.active = false;
                e.retryAt = 0;
            }
            for (auto& slot : slots) slot.since = ticks;
            dirty = true;
            return;
        }
        const native::Selection current{snapshot->target_id, snapshot->player_address};
        if (current != owner) {
            entries.clear();
            slots = {};
            owner = current;
            hasSource = false;
            dirty = true;
        }
        for (uint32_t part = 0; part < slots.size(); ++part) {
            auto& slot = slots[part];
            const auto& info = snapshot->equipment[part];
            const auto wear = snapshot->wear[part];
            const auto handle = wear && info.model_path[0] ? info.generation : 0;
            if (slot.handle == handle && (!handle || slot.wear == wear)) continue;
            if (handle && slot.wear != wear) {
                std::erase_if(entries, [part](const Entry& e) { return e.binding.target.part == part; });
                dirty = true;
                slot = {};
                slot.wear = wear;
            }
            if (!slot.handle) slot.since = ticks;
            slot.handle = handle;
            for (auto& e : entries) if (e.binding.target.part == part) {
                e.handle = 0;
                e.applied = -1;
                e.retryAt = 0;
                if (!handle) e.Stop();
            }
        }
    }

    // One result per configured or still controlled target, from the same
    // name directory used to submit manual requests.
    void ResolveBinding(mapping::Binding binding, bool selected, bool authorized,
                        std::optional<uint32_t> index, bool uncertain) {
        auto it = Find(binding.target);
        const bool added = selected && (it == entries.end() || !it->selected || it->binding.rule != binding.rule);
        if (it == entries.end()) {
            if (!selected) return;
            entries.push_back({std::move(binding)});
            it = entries.end() - 1;
            dirty = true;
        } else if (!selected || it->binding.rule != binding.rule) {
            it->Stop();
            it->binding.rule = binding.rule;
            dirty = true;
        }
        auto& e = *it;
        const auto& slot = slots[e.binding.target.part];
        if (added) e.revision = ++revision;
        e.wear = slot.wear;
        e.selected = selected;
        e.authorized = authorized;
        e.handle = index ? slot.handle : 0;
        e.key = index.value_or(0);
        e.missing = !index && !uncertain ? slot.handle : 0;
        if (e.missing) e.Release();
    }

    uint64_t NextRestore() const {
        uint64_t next = UINT64_MAX;
        if (verified) for (const auto& e : entries)
            if (e.handle && e.restoring && e.retryAt > now) next = std::min(next, e.retryAt);
        return next;
    }

    bool FastPoll() const {
        return verified && std::ranges::any_of(entries, [&](const Entry& e) {
            return e.handle && (e.restoring ? now >= e.retryAt : enabled && e.authorized && e.selected);
        });
    }

    template<class Capture, class PoseUpdate>
    void UpdateSelected(Capture& capture, PoseUpdate& update, uint64_t time, Timing* counters = nullptr) {
        timing = counters;
        now = time;
        if (!verified) {
            capture.SetTarget({});
            diagnostics = {};
            return;
        }
        const bool active = Activate();
        bool restore = false;
        for (auto& e : entries) {
            e.attempted = false;
            restore |= e.restoring && e.handle && now >= e.retryAt;
        }
        // Finish outstanding restores before sampling. A reauthorized key
        // can first become active on the next update, with a new readback.
        if (restore && active) Apply(nullptr);
        Run(capture, update, active);
        for (auto& e : entries)
            if (e.restoring && e.attempted && ++e.failures >= 4) e.retryAt = now + 250;
    }

    // One capture instance per session. The caller owns the PoseUpdate scratch.
    template<class Capture, class PoseUpdate>
    void Update(Capture& capture, PoseUpdate& update, Timing* counters = nullptr) {
        timing = counters;
        if (entries.empty() || (!enabled && !HasControl())) {
            capture.SetTarget({});
            diagnostics = {};
            return;
        }
        for (auto& e : entries) e.attempted = false;
        Run(capture, update, Refresh());
    }

private:
    template<class Capture, class PoseUpdate>
    void Run(Capture& capture, PoseUpdate& update, bool active) {
        capture.SetTarget(active ? owner : native::Selection{});
        if (!active) {
            diagnostics = {};
            return Apply(nullptr);
        }
        using native::PoseStatus;
        update.frame.sequence = 0;
        const auto begin = Start();
        const auto status = capture.Latest(seen, update);
        if (timing) {
            timing->latest += Timing::Clock::now() - begin;
            ++timing->polls;
        }
        diagnostics.status = status;
        const auto& sample = update.frame;
        diagnostics.sequence = sample.sequence;
        const bool fresh = sample.sequence > seen;
        seen = std::max(seen, sample.sequence);
        if (status == PoseStatus::NoUpdate) return Apply(nullptr);
        if ((status != PoseStatus::Ready && status != PoseStatus::Partial) ||
            sample.source.selection != owner ||
            (hasSource && (source != sample.source || !native::SameAppearance(appearance, sample.appearance)))) {
            StopAll();
            diagnostics = {status, sample.sequence};
            return Apply(nullptr);
        }
        if (!fresh) return Apply(nullptr);
        source = sample.source;
        appearance = sample.appearance;
        hasSource = true;
        const auto evaluation = Start();
        diagnostics.mouth = geometry::EvaluateMouth(update.standard, need.mouth);
        diagnostics.eyes = geometry::EvaluateEyes(update.standard, need.eyes);
        diagnostics.signals = semantic::Evaluate(request, diagnostics.mouth, diagnostics.eyes);
        if (timing) {
            timing->evaluate += Timing::Clock::now() - evaluation;
            ++timing->samples;
        }
        Apply(&diagnostics.signals, sample.ticks);
    }
};

} // namespace facial_expression::execution
