#pragma once
#include "../facial_expression/execution/Session.hpp"
#include "Configuration.hpp"
#include <deque>
#include <functional>
#include <mutex>

namespace morphgui {
namespace execution = facial_expression::execution;
namespace mapping = facial_expression::mapping;
namespace semantic = facial_expression::semantic;
namespace native = facial_expression::native;

struct Expressions {
    struct Slot {
        panel::config::Identity id{};
        bool complete{};
        std::vector<std::vector<std::string>> meshes;
        std::set<panel::config::Key> duplicates;
    };
    std::array<Slot, MHWI_EQUIPMENT_SLOTS> slots;
    std::optional<execution::Session> session;
    enum class Installation { Pending, Installing, Ready, CreateFailed, Failed };
    Installation installation{Installation::Pending};
    bool enabled{}, enumerate{}, measure{};
    panel::config::Error error{};
    HANDLE wake{};
    using Lock = std::unique_lock<std::recursive_mutex>;
    using Command = std::function<void(Lock&)>;
    std::deque<Command> commands;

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
        post([command = std::move(command)](Lock&) { command(); });
    }

    void post(Command command) {
        commands.push_back(std::move(command));
        if (wake) SetEvent(wake);
    }

    // Only the open picker needs names outside the configured meshes.
    void catalogue(const panel::EquipmentApi& api, const panel::config::Configuration& config) {
        for (uint32_t part = 0; part < slots.size(); ++part) {
            auto& slot = slots[part];
            const auto* current = config.current(part);
            if (!current || !current->ready()) { slot = {}; continue; }
            if (slot.id != current->id) slot = {current->id};
            if (!enumerate || slot.complete) continue;
            slot.meshes.resize(config.snapshot()->equipment[part].mesh_count);
            slot.complete = true;
            slot.duplicates.clear();
            for (uint32_t mesh = 0; mesh < slot.meshes.size(); ++mesh) {
                if (!panel::readEquipmentNames(api, slot.id.generation, mesh, slot.meshes[mesh])) {
                    slot.complete = false;
                    break;
                }
                std::set<std::string_view> seen;
                for (const auto& name : slot.meshes[mesh])
                    if (!seen.insert(name).second) slot.duplicates.emplace(mesh, name);
            }
        }
        enumerate = false;
    }

    template<class Sync>
    void drain(Lock& lock, Sync sync) {
        if (commands.empty()) return;
        const auto until = Clock::now() + std::chrono::milliseconds(8);
        for (auto left = commands.size(); left; --left) {
            auto command = std::move(commands.front());
            commands.pop_front();
            command(lock);
            sync();
            if (Clock::now() >= until) break;
        }
        if (!commands.empty() && wake) SetEvent(wake);
    }

    template<class Capture, class Sample>
    bool update(Capture& capture, Sample& sample, uint64_t now) {
        const auto begin = measure ? Timing::Clock::now() : Timing::Clock::time_point{};
        session->UpdateSelected(capture, sample, now, measure ? &counters : nullptr);
        const bool active = session->FastPoll();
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
