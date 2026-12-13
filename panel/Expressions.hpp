#pragma once
#include "../facial_expression/execution/Session.hpp"
#include "EquipmentClient.hpp"
#include <functional>

namespace morphgui {
namespace execution = facial_expression::execution;
namespace mapping = facial_expression::mapping;
namespace semantic = facial_expression::semantic;
namespace native = facial_expression::native;

struct Expressions {
    struct Slot {
        uint64_t handle{}, wear{};
        std::string model;
        std::vector<std::vector<std::string>> meshes;
        std::vector<uint32_t> confirmed;

        bool allows(uint64_t current, uint32_t mesh) const {
            return current == wear && std::ranges::find(confirmed, mesh) != confirmed.end();
        }
    };
    std::array<Slot, MHWI_EQUIPMENT_SLOTS> slots;
    std::optional<execution::Session> session;
    enum class Installation { Pending, Installing, Ready, CreateFailed, Failed };
    Installation installation{Installation::Pending};
    bool enabled{}, enumerate{}, measure{};
    HANDLE wake{};
    std::vector<std::function<void()>> commands;

    using Timing = execution::Timing;
    using Clock = Timing::Clock;
    static constexpr std::array<unsigned, 5> retrySeconds{2, 8, 20, 30, 60};
    size_t autoRetries{};
    Clock::duration retryRemaining{};
    std::optional<Clock::time_point> retryTick;

    void finishInstall(bool installed, bool createFailed, Clock::time_point now) {
        installation = installed ? Installation::Ready :
            createFailed ? Installation::CreateFailed : Installation::Failed;
        if (installation == Installation::CreateFailed && autoRetries < retrySeconds.size()) {
            retryRemaining = std::chrono::seconds(retrySeconds[autoRetries]);
            retryTick = now;
        } else {
            retryTick.reset();
            retryRemaining = {};
        }
    }

    bool takeAutoRetry(bool eligible, Clock::time_point now) {
        if (installation != Installation::CreateFailed || autoRetries == retrySeconds.size()) return false;
        // Freeze the remaining interval while the session has no eligible target.
        if (retryTick) retryRemaining -= now - *retryTick;
        if (!eligible) {
            retryTick.reset();
            return false;
        }
        retryTick = now;
        if (retryRemaining > Clock::duration::zero()) return false;
        ++autoRetries;
        return true;
    }

    Timing counters{}, last{};
    Timing::Clock::time_point start{};
    Timing::Clock::duration updates{}, lastUpdates{};
    unsigned ticks{}, lastTicks{};
    double seconds{};

    void post(std::function<void()> command) {
        commands.push_back(std::move(command));
        if (wake) SetEvent(wake);
    }

    // Only used for the open picker. Session resolves live targets independently.
    void catalogue(const panel::EquipmentApi& api) {
        for (uint32_t part = 0; part < slots.size(); ++part) {
            auto& slot = slots[part];
            MHWI_EquipmentInfo info{};
            if (!api.at(part, &info)) { slot.handle = 0; continue; }
            if (slot.handle == info.generation) continue;
            slot.handle = 0;
            const auto wear = api.wear(info.generation);
            if (!wear) continue;
            if (wear != slot.wear || slot.model != info.model_path) slot.confirmed.clear();
            slot.wear = wear;
            slot.model = info.model_path;
            slot.meshes.resize(info.mesh_count);
            uint32_t mesh = 0;
            for (; mesh < info.mesh_count; ++mesh)
                if (!panel::readEquipmentNames(api, info.generation, mesh, slot.meshes[mesh])) break;
            if (mesh == info.mesh_count) slot.handle = info.generation;
        }
    }

    void enable(bool on) {
        enabled = on;
        session->Enable(on);
    }

    template<class Capture, class Sample>
    bool update(const panel::EquipmentApi& api, Capture& capture, Sample& sample, bool available) {
        if (!session) session.emplace(execution::EquipmentApi{
            api.at, api.wear, api.mesh, api.status, api.name, api.weight, api.write});
        if (available) {
            for (auto& command : commands) command();
            if (enumerate) catalogue(api);
        } else enable(false);
        commands.clear();
        enumerate = false;
        const auto begin = measure ? Timing::Clock::now() : Timing::Clock::time_point{};
        session->Update(capture, sample, [&](const mapping::Target& target, uint64_t wear, uint64_t) {
            const auto& slot = slots[target.part];
            return slot.model == target.model && slot.allows(wear, target.mesh);
        }, measure ? &counters : nullptr);
        const bool active = session->HasControl() || (enabled && !session->Entries().empty());
        if (measure && active) {
            if (!ticks && !seconds) start = begin;
            const auto end = Timing::Clock::now();
            updates += end - begin;
            ++ticks;
            if (end - start >= std::chrono::seconds(1)) {
                seconds = std::chrono::duration<double>(end - start).count();
                last = counters;
                lastUpdates = updates;
                lastTicks = ticks;
                counters = {};
                updates = {};
                ticks = 0;
                start = end;
            }
        } else if (ticks || seconds) {
            seconds = 0;
            counters = {};
            updates = {};
            ticks = 0;
        }
        return active;
    }
};
}
