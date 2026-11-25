#pragma once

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

// All coordinates are on the 160 x 120 observation grid. Reference frames
// use the same fixed camera position as the images to be observed.
struct BalloonCalibration {
    int nozzle_x;
    int nozzle_y;
    int bed_left;
    int bed_right;
};

enum class BalloonState { uncalibrated, invalid_frame, no_candidate, ambiguous, candidate, present };

struct BalloonObservation {
    BalloonState state = BalloonState::uncalibrated;
    int x = 0, y = 0, width = 0, height = 0;
    unsigned area = 0; // observation-grid pixels, not a physical measurement
};

class BalloonPresence {
public:
    static bool calibration_valid(const BalloonCalibration &geometry);
    bool calibrate(const BalloonFrame &reference, const BalloonCalibration &geometry);
    // Call on camera loss or failed decode. Calibrate again after moving the camera.
    void invalidate();
    BalloonObservation observe(const BalloonFrame &frame, uint64_t sequence, uint64_t received_us);

private:
    static constexpr int width = 160;
    static constexpr int height = 120;
    static constexpr int cells = width * height;
    using Color = std::array<uint8_t, 3>;

    bool calibrated_ = false;
    BalloonCalibration calibration_{};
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
    BalloonObservation find_candidate();
};

}
