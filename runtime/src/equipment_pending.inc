// Execution owns weak pairs. Wear changes invalidate a slot, reload leaves
// consumption to recording and submission. Neither releases a list's lease.
std::map<PairKey, std::weak_ptr<WeightPair>> pending;

void invalidate_pending(unsigned part) noexcept {
    for (auto it = pending.begin(); it != pending.end();) {
        auto pair = it->second.lock();
        if (!pair || pair->part == part) it = pending.erase(it);
        else ++it;
    }
}
