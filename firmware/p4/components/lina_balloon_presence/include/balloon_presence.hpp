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

// All coordinates are on the 160 x 120 observation grid. Set both bed coordinates to zero
// to learn the bed and the connector from the reference image.
struct BalloonCalibration {
    int nozzle_x;
    int nozzle_y;
    int bed_left;
    int bed_right;
};

enum class BalloonState { uncalibrated, invalid_frame, view_changed, no_candidate, ambiguous, candidate, present };

struct BalloonObservation {
    BalloonState state = BalloonState::uncalibrated;
    int x = 0, y = 0, width = 0, height = 0;
    unsigned area = 0; // observation-grid pixels, not a physical measurement
    NozzleObservation nozzle{};
    bool near_detected_nozzle = false;
};

class BalloonPresence {
public:
    static bool nozzle_in_grid(int x, int y);
    static bool calibration_valid(const BalloonCalibration &geometry);
    bool calibrate(const BalloonFrame &reference, const BalloonCalibration &geometry);
    bool restore_reference(const ObservationGrid &image, const BalloonCalibration &geometry);
    const ObservationGrid &reference_image() const { return reference_; }
    BalloonCalibration learned_geometry() const { return learned_geometry_; }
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
    bool automatic_geometry_ = false;
    BalloonCalibration calibration_{}, learned_geometry_{};
    NozzleTracker nozzle_tracker_{};
    NozzleObservation previous_nozzle_{};
    uint64_t next_global_search_us_ = 0;
    int reference_dx_ = 0, reference_dy_ = 0;
    unsigned nozzle_frames_ = 0;
    bool relocated_view_ = false;
    uint64_t last_sequence_ = 0;
    uint64_t last_received_us_ = 0;
    uint64_t first_candidate_us_ = 0;
    unsigned consecutive_ = 0;
    BalloonObservation previous_{};

    std::array<Color, cells> reference_{};
    std::array<Color, cells> current_{};
    std::array<uint8_t, cells> mask_{};
    std::array<uint8_t, cells> eroded_{};
    std::array<uint16_t, cells> queue_{};

    static bool frame_valid(const BalloonFrame &frame);
    static void sample(const BalloonFrame &frame, std::array<Color, cells> &grid);
    int bed_at(int x) const;
    void create_mask();
    bool reference_matches(int dx, int dy) const;
    NozzleObservation track_nozzle(uint64_t received_us, bool learned_view);
    void reset_presence();
    BalloonObservation find_candidate(const NozzleObservation &nozzle);
};

}
