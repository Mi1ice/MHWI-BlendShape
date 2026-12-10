struct MeshProof {
    MHWI_MeshEvidence content{};
    uint64_t wear{}, revision{}, seen{};
    mhwi::equipment::ModelBoneRange bones;
    std::array<mhwi::MeshBinding, 2> mesh;

    bool matches(const std::array<mhwi::MeshBinding, 2>& candidate) const {
        for (size_t i = 0; i < mesh.size(); ++i)
            if (mesh[i].generation != candidate[i].generation || mesh[i].stream.lock() != candidate[i].stream.lock()) return false;
        return true;
    }

    bool current(uint64_t frame_number) const {
        return content.id && frame_number - seen <= 1 && mesh[0].current() && mesh[1].current();
    }
};

struct WeightOverride {
    using Weights = std::vector<std::pair<uint32_t, float>>;
    std::optional<DrawTarget> target;
    uint64_t watch_until{}, next_evidence{};
    MeshProof proof{};
    Weights weights, next;
    uint64_t epoch = 1;
    uint64_t expires{};
    std::optional<SampledRecord> sampled;

    void release() {
        if (!weights.empty()) ++epoch;
        weights.clear();
    }

    void invalidate() {
        release();
        proof = {};
    }

    void watch(DrawTarget requested, uint64_t now) {
        if (target != requested || now > watch_until) invalidate();
        target = requested;
        watch_until = now + 100;
    }

    void publish(uint64_t now) {
        const auto key_matches = [](const auto& a, const auto& b) { return a.first == b.first; };
        if (!std::equal(weights.begin(), weights.end(), next.begin(), next.end(), key_matches)) ++epoch;
        weights.swap(next);
        expires = now + 100;
    }

    bool active(uint64_t frame_number, uint64_t now) const {
        return !weights.empty() && now <= expires && proof.current(frame_number);
    }

    void sample(const SampledRecord* manual, uint64_t frame_number, uint64_t now) {
        sampled.reset();
        if (!manual || manual->wear != proof.wear || manual->revision != proof.revision || !active(frame_number, now)) {
            release();
            return;
        }
        sampled = *manual;
        for (const auto& [key, value] : weights) sampled->weights[key] = value;
        sampled->requested = true;
        sampled->override_epoch = epoch;
    }
};

WeightOverride weight_override;

// Also used at the public entry points and before the GPU consumes a recording.
bool same_bone_range(uintptr_t model) {
    return mhwi::equipment::read_model_bone_range(
        [](uintptr_t address, auto& value) { return read_value(address, value); }, model) == weight_override.proof.bones;
}
