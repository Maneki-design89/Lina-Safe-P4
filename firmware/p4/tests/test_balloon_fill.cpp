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

static void circle(std::vector<uint8_t> &pixels, int radius, int offset_y = 0)
{
    const int center_x = nozzle_x + radius + 1;
    for (int dy = -radius; dy <= radius; ++dy) {
        for (int dx = -radius; dx <= radius; ++dx) {
            if (dx * dx + dy * dy <= radius * radius) {
                paint(pixels, center_x + dx, nozzle_y + offset_y + dy, 197);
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
    const auto observe = [&](lina::BalloonPresence &detector, const std::vector<uint8_t> &image) {
        ++sequence;
        return detector.observe(view(image), sequence, sequence * 70000);
    };
    auto small = reference;
    circle(small, 8);
    for (int i = 0; i < 8; ++i) assert(observe(active, small).state != BalloonState::present);

    auto filled = reference;
    circle(filled, 24);
    lina::BalloonPresence restarted;
    assert(restarted.restore_nozzle(signature));
    assert(observe(restarted, filled).state != BalloonState::present);
    assert(observe(restarted, filled).state != BalloonState::present);
    for (int i = 0; i < 6; ++i) observe(restarted, filled);
    const auto stable = observe(restarted, filled);
    assert(stable.state == BalloonState::present);
    assert(stable.fill_diameter_grid >= lina::minimum_fill_diameter_grid);

    // Cover one quadrant of an already filled balloon. Keep the nozzle visible.
    auto partly_obscured = filled;
    for (int y = nozzle_y + 4; y <= nozzle_y + 30; ++y) {
        for (int x = nozzle_x + 29; x <= nozzle_x + 55; ++x) {
            paint(partly_obscured, x, y, 54);
        }
    }
    // The balloon-side portion of the connector is hidden as well.
    for (int y = nozzle_y - 9; y <= nozzle_y + 9; ++y) {
        for (int x = nozzle_x - 8; x <= nozzle_x; ++x) {
            paint(partly_obscured, x, y, 54);
        }
    }
    lina::BalloonPresence partial;
    assert(partial.restore_nozzle(signature));
    for (int i = 0; i < 8; ++i) observe(partial, partly_obscured);
    assert(observe(partial, partly_obscured).state == BalloonState::present);

    std::vector<uint8_t> hidden_nozzle(stride * height, 34);
    circle(hidden_nozzle, 24);
    assert(observe(restarted, hidden_nozzle).state != BalloonState::present);
    for (int i = 0; i < 8; ++i) observe(restarted, filled);
    assert(observe(restarted, filled).state == BalloonState::present);

    auto offset = reference;
    circle(offset, 24, -18);
    for (int i = 0; i < 8; ++i) assert(observe(restarted, offset).state != BalloonState::present);

    ++sequence;
    auto invalid = view(filled);
    invalid.size = 12;
    assert(restarted.observe(invalid, sequence, sequence * 70000).state == BalloonState::invalid_frame);
    std::puts("PASS: existing large balloon, partial cover, threshold, off-axis body and lost nozzle");
}
