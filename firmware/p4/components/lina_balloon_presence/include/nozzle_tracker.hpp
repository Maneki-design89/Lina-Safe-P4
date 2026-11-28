#pragma once

#include <array>
#include <cstdint>

namespace lina {

inline constexpr int observation_width = 160;
inline constexpr int observation_height = 120;
using ObservationGrid = std::array<std::array<uint8_t, 3>, observation_width * observation_height>;

enum class NozzleState { unavailable, missing, ambiguous, searching, found };

struct NozzleObservation {
    NozzleState state = NozzleState::unavailable;
    int x = 0, y = 0;
    bool translation_only = false;
};

class NozzleTracker {
public:
    bool learn(const ObservationGrid &reference, int x, int y);
    NozzleObservation locate(const ObservationGrid &image, int hint_x, int hint_y, bool search_all) const;

private:
    struct Probe {
        int8_t ax, ay, bx, by;
        int16_t contrast;
        uint8_t section;
    };
    struct Pattern {
        std::array<Probe, 36> probes{};
    };
    static constexpr int variant_count = 15;
    std::array<Pattern, variant_count> patterns_{};
    unsigned count_ = 0;
    int score(const ObservationGrid &image, const Pattern &pattern, int x, int y) const;
};

}
