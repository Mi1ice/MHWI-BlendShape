#pragma once

#include <algorithm>
#include <cstdint>
#include <limits>
#include <memory>
#include <vector>

namespace mhwi {

// Recording references may survive GPU completion, including lists that
// have been closed and can still be submitted. Call under the recording lock.
class ShapeSlots {
public:
    explicit ShapeSlots(unsigned capacity) : entries_(capacity) {}

    std::shared_ptr<const unsigned> acquire(std::uint64_t completed) {
        if (completed == (std::numeric_limits<std::uint64_t>::max)()) return {};
        for (unsigned i = 0; i < entries_.size(); ++i) {
            auto& entry = entries_[i];
            if (entry.recording.expired() && entry.last_submission <= completed) {
                auto lease = std::make_shared<const unsigned>(i);
                entry.recording = lease;
                return lease;
            }
        }
        return {};
    }

    void submitted(unsigned slot, std::uint64_t fence_value) {
        auto& last = entries_[slot].last_submission;
        last = (std::max)(last, fence_value);
    }

private:
    struct Entry {
        std::weak_ptr<const unsigned> recording;
        std::uint64_t last_submission = 0;
    };
    std::vector<Entry> entries_;
};

} // namespace mhwi
