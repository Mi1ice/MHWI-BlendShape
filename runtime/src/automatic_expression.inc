// FE-001. The first audited target only. These hashes include skin bytes and
// the skeleton mapping, beyond the ordinary position/topology validation.
constexpr DrawTarget expression_target{MHWI_HEAD, 2};
constexpr std::string_view expression_model = "pl/f_equip/pl004_0000/helm/mod/f_helm004_0000.mod3";

struct ExpressionProof {
    uint64_t wear{}, revision{}, seen{};
    std::array<mhwi::MeshBinding, 2> mesh;
    bool verified{};

    bool matches(const std::array<mhwi::MeshBinding, 2>& candidate) const {
        for (size_t i = 0; i < mesh.size(); ++i)
            if (mesh[i].generation != candidate[i].generation || mesh[i].stream.lock() != candidate[i].stream.lock()) return false;
        return true;
    }

    bool current(uint64_t frame_number) const {
        return verified && frame_number - seen <= 1 && mesh[0].current() && mesh[1].current();
    }
};

struct AutomaticExpression {
    using Weights = std::vector<std::pair<uint32_t, float>>;
    ExpressionProof proof{};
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
        sampled->automatic_epoch = epoch;
    }
};

AutomaticExpression automatic_expression;
