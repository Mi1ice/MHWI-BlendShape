// Derived by derive.py from the adjacent runtime.
    const auto active = [](float weight) { return weight != 0.f; };
    const auto first = std::find_if(values.begin(), values.end(), active);
    if (first == values.end()) return true;
    const size_t begin_key = first - values.begin();
    const size_t end_key = std::find_if(values.rbegin(), values.rend(), active).base() - values.begin();
    for (size_t i = 0; i < source.size() / stride; ++i) {
        std::array<float, 3> delta{};
        for (size_t k = begin_key; k < end_key; ++k) {
            const auto& offset = keys[k].offset_at(i);
            for (size_t axis = 0; axis < 3; ++axis) delta[axis] += values[k] * offset[axis];
        }
        if (delta == std::array<float, 3>{}) continue;
        std::array<float, 3> position;
        std::memcpy(position.data(), source.data() + i * stride, sizeof(position));
        for (size_t axis = 0; axis < 3; ++axis) position[axis] += delta[axis];
        std::memcpy(record + i * stride, position.data(), sizeof(position));
    }
    return true;
