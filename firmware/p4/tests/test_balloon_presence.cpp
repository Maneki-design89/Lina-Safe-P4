#include "balloon_presence.hpp"

#include <cassert>
#include <cstdio>
#include <vector>

constexpr unsigned width = 640;
constexpr unsigned height = 480;
constexpr unsigned stride = width * 3;

static lina::BalloonFrame view(const std::vector<uint8_t> &bytes)
{
    return {bytes.data(), bytes.size(), stride, width, height};
}

static void ellipse(std::vector<uint8_t> &bytes, int cx, int cy, int rx, int ry)
{
    for (int y = cy - ry; y <= cy + ry; ++y) {
        for (int x = cx - rx; x <= cx + rx; ++x) {
            const int dx = x - cx, dy = y - cy;
            if (dx * dx * ry * ry + dy * dy * rx * rx <= rx * rx * ry * ry) {
                for (int sub_y = 0; sub_y < 4; ++sub_y) {
                    for (int sub_x = 0; sub_x < 4; ++sub_x) {
                        const size_t offset = (4 * y + sub_y) * stride + (4 * x + sub_x) * 3;
                        bytes[offset] = 165;
                        bytes[offset + 1] = 196;
                        bytes[offset + 2] = 216;
                    }
                }
            }
        }
    }
}

int main()
{
    using lina::BalloonState;
    const std::vector<uint8_t> reference(stride * height, 32);
    std::vector<uint8_t> pixels = reference;
    lina::BalloonPresence detector;
    assert(detector.observe(view(pixels), 1, 100000).state == BalloonState::uncalibrated);
    assert(!detector.calibrate(view(reference), {60, 100, 100, 100}));
    assert(detector.calibrate(view(reference), {60, 64, 100, 100}));
    assert(detector.observe(view(pixels), 1, 100000).state == BalloonState::no_candidate);
    pixels.assign(pixels.size(), 75);
    assert(detector.observe(view(pixels), 2, 170000).state == BalloonState::no_candidate);
    ellipse(pixels, 125, 60, 19, 15);
    assert(detector.observe(view(pixels), 3, 240000).state == BalloonState::no_candidate);

    pixels = reference;
    ellipse(pixels, 75, 60, 19, 15);
    assert(detector.observe(view(pixels), 4, 310000).state == BalloonState::candidate);
    assert(detector.observe(view(pixels), 5, 380000).state == BalloonState::candidate);
    auto result = detector.observe(view(pixels), 6, 450000);
    assert(result.state == BalloonState::present && result.area > 500);
    assert(detector.observe(view(pixels), 6, 460000).state == BalloonState::invalid_frame);
    assert(detector.observe(view(pixels), 5, 470000).state == BalloonState::invalid_frame);
    assert(detector.observe(view(pixels), 7, 520000).state == BalloonState::candidate);
    assert(detector.observe(view(pixels), 8, 590000).state == BalloonState::candidate);
    assert(detector.observe(view(pixels), 9, 1150000).state == BalloonState::candidate);
    auto truncated = view(pixels);
    truncated.size /= 2;
    assert(detector.observe(truncated, 10, 1220000).state == BalloonState::invalid_frame);

    detector.invalidate();
    assert(detector.observe(view(pixels), 11, 1290000).state == BalloonState::candidate);
    assert(detector.calibrate(view(reference), {72, 64, 100, 100}));
    pixels = reference;
    ellipse(pixels, 61, 64, 11, 15);
    ellipse(pixels, 88, 64, 11, 15);
    assert(detector.observe(view(pixels), 1, 100000).state == BalloonState::ambiguous);
    std::puts("PASS: calibration, exposure shift, loose object, confirmation, duplicates, timeout and ambiguity");
}
