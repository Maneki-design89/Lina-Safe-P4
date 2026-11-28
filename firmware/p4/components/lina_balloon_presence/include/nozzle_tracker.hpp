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
    int scale_percent = 100;
};

struct NozzleProbe {
    int16_t ax, ay, bx, by, contrast, section;
};

struct NozzleSignature {
    uint16_t count = 0;
    uint16_t position_hint = 0;
    std::array<NozzleProbe, 36> probes{};
};

class NozzleTracker {
public:
    bool learn(const ObservationGrid &reference, int x, int y);
    static bool signature_valid(const NozzleSignature &signature);
    bool restore(const NozzleSignature &signature);
    const NozzleSignature &signature() const { return signature_; }
    NozzleObservation training_hint() const;
    NozzleObservation locate(const ObservationGrid &image, int hint_x, int hint_y, bool search_all,
                             int local_radius = 8) const;

private:
    struct Pattern {
        std::array<NozzleProbe, 36> probes{};
    };
    static constexpr int variant_count = 15;
    std::array<Pattern, variant_count> patterns_{};
    NozzleSignature signature_{};
    int score(const ObservationGrid &image, const Pattern &pattern, int x, int y) const;
};

}
