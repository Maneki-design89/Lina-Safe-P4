#pragma once

#include "nozzle_tracker.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

namespace lina {

struct BalloonFrame {
    const uint8_t *bgr;
    size_t size;
    size_t stride;
    unsigned width;
    unsigned height;
};

// All coordinates are on the 160 x 120 grid. Two zero bed coordinates select nozzle-only learning.
struct BalloonCalibration {
    int nozzle_x;
    int nozzle_y;
    int bed_left;
    int bed_right;
};

enum class BalloonState {
    uncalibrated, invalid_frame, nozzle_required, nozzle_only, no_candidate, ambiguous, candidate, present
};

inline constexpr unsigned minimum_fill_diameter_grid = 36;

struct BalloonObservation {
    BalloonState state = BalloonState::uncalibrated;
    int x = 0, y = 0, width = 0, height = 0;
    unsigned area = 0; // observation-grid pixels, not a physical measurement
    NozzleObservation nozzle{};
    unsigned fill_diameter_grid = 0;
};

class BalloonPresence {
public:
    static bool nozzle_in_grid(int x, int y);
    static bool calibration_valid(const BalloonCalibration &geometry);
    bool calibrate(const BalloonFrame &reference, const BalloonCalibration &geometry);
    bool restore_nozzle(const NozzleSignature &signature);
    const NozzleSignature &nozzle_signature() const { return nozzle_tracker_.signature(); }
    // Call on camera loss or failed decode.
    void invalidate();
    void reset_sequence();
    BalloonObservation observe(const BalloonFrame &frame, uint64_t sequence, uint64_t received_us);

private:
    static constexpr int width = observation_width;
    static constexpr int height = observation_height;
    static constexpr int cells = width * height;
    using Color = std::array<uint8_t, 3>;

    bool calibrated_ = false;
    bool nozzle_mode_ = false;
    BalloonCalibration calibration_{};
    NozzleTracker nozzle_tracker_{};
    NozzleObservation previous_nozzle_{};
    uint64_t next_global_search_us_ = 0;
    unsigned nozzle_frames_ = 0;
    uint64_t last_sequence_ = 0;
    uint64_t last_received_us_ = 0;
    uint64_t first_candidate_us_ = 0;
    unsigned consecutive_ = 0;
    BalloonObservation previous_{};
    BalloonObservation previous_fill_{};
    uint64_t last_fill_us_ = 0, seed_started_us_ = 0, threshold_since_us_ = 0;
    unsigned seed_diameter_ = 0, seed_frames_ = 0, growth_peak_ = 0, growth_steps_ = 0, threshold_frames_ = 0;
    int fill_scale_percent_ = 100;
    bool fill_confirmed_ = false;

    std::array<Color, cells> reference_{};
    std::array<Color, cells> current_{};
    std::array<uint8_t, cells> mask_{};
    std::array<uint8_t, cells> eroded_{};
    std::array<uint16_t, cells> queue_{};

    static bool frame_valid(const BalloonFrame &frame);
    static void sample(const BalloonFrame &frame, std::array<Color, cells> &grid);
    int bed_at(int x) const;
    void create_mask();
    NozzleObservation track_nozzle(uint64_t received_us);
    void reset_presence();
    void reset_fill();
    BalloonObservation find_fill_candidate(const NozzleObservation &nozzle) const;
    BalloonObservation track_fill(const NozzleObservation &nozzle, uint64_t received_us);
    BalloonObservation find_candidate();
};

}
