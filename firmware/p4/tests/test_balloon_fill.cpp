#include "balloon_presence.hpp"

#include <cassert>
#include <cstdio>
#include <vector>

constexpr unsigned width = 640, height = 480, stride = width * 3;
constexpr int nozzle_x = 60, nozzle_y = 61;

static lina::BalloonFrame view(const std::vector<uint8_t> &pixels)
{
    return {pixels.data(), pixels.size(), stride, width, height};
}

static void paint(std::vector<uint8_t> &pixels, int x, int y, uint8_t value)
{
    for (int sy = 0; sy < 4; ++sy) {
        for (int sx = 0; sx < 4; ++sx) {
            const auto i = (4 * y + sy) * stride + (4 * x + sx) * 3;
            pixels[i] = pixels[i + 1] = pixels[i + 2] = value;
        }
    }
}

static void circle(std::vector<uint8_t> &pixels, int radius)
{
    const int center_x = nozzle_x + radius + 1;
    for (int dy = -radius; dy <= radius; ++dy) {
        for (int dx = -radius; dx <= radius; ++dx) {
            if (dx * dx + dy * dy <= radius * radius) {
                paint(pixels, center_x + dx, nozzle_y + dy, 197);
            }
        }
    }
}

int main()
{
    using lina::BalloonState;
    std::vector<uint8_t> reference(stride * height, 34);
    for (int dy = -10; dy <= 9; ++dy) {
        for (int dx = -32; dx <= 0; ++dx) {
            unsigned block = (dx + 32) / 3 + 11 * ((dy + 10) / 3);
            block = (block ^ 0x9e3779b9U) * 0x85ebca6bU;
            block ^= block >> 16;
            paint(reference, nozzle_x + dx, nozzle_y + dy, static_cast<uint8_t>(30 + block % 201U));
        }
    }

    lina::BalloonPresence active;
    assert(active.calibrate(view(reference), {nozzle_x, nozzle_y, 0, 0}));
    const auto signature = active.nozzle_signature();
    unsigned sequence = 0;
    bool confirmed = false;
    for (int radius = 8; radius <= 24; radius += 2) {
        auto frame = reference;
        circle(frame, radius);
        for (int repeat = 0; repeat < 5; ++repeat) {
            ++sequence;
            const auto observation = active.observe(view(frame), sequence, sequence * 70000);
            if (observation.fill_diameter_grid < lina::minimum_fill_diameter_grid) {
                assert(observation.state != BalloonState::present);
            }
            if (observation.state == BalloonState::present) confirmed = true;
        }
    }
    assert(confirmed);
    std::vector<uint8_t> obscured(stride * height, 34);
    circle(obscured, 24);
    ++sequence;
    assert(active.observe(view(obscured), sequence, sequence * 70000).state != BalloonState::present);
    auto stale = view(obscured);
    stale.size = 12;
    ++sequence;
    assert(active.observe(stale, sequence, sequence * 70000).state == BalloonState::invalid_frame);
    auto already_filled = reference;
    circle(already_filled, 24);
    for (int i = 0; i < 8; ++i) {
        ++sequence;
        assert(active.observe(view(already_filled), sequence, sequence * 70000).state != BalloonState::present);
    }

    lina::BalloonPresence interrupted;
    assert(interrupted.restore_nozzle(signature));
    sequence = 0;
    auto small = reference;
    auto large = reference;
    circle(small, 8);
    circle(large, 25);
    for (int i = 0; i < 8; ++i) {
        ++sequence;
        assert(interrupted.observe(view(small), sequence, sequence * 70000).state != BalloonState::present);
    }
    for (int i = 0; i < 10; ++i) {
        ++sequence;
        assert(interrupted.observe(view(large), sequence, sequence * 70000).state != BalloonState::present);
    }

    ++sequence;
    auto invalid = view(large);
    invalid.size = 12;
    assert(interrupted.observe(invalid, sequence, sequence * 70000).state == BalloonState::invalid_frame);
    std::puts("PASS: optical threshold, gradual growth, connector occlusion, sudden large body, and invalid frame");
}
