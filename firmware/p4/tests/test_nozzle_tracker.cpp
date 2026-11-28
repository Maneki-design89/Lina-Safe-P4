#include "nozzle_tracker.hpp"

#include <cassert>
#include <cstdlib>
#include <cstdio>

using lina::NozzleState;
constexpr int width = lina::observation_width;

static void copy_connector(const lina::ObservationGrid &from, int source_x, int source_y,
                           lina::ObservationGrid &to, int x, int y)
{
    for (int dy = -10; dy <= 9; ++dy) {
        for (int dx = -32; dx <= 1; ++dx) {
            to[(y + dy) * width + x + dx] = from[(source_y + dy) * width + source_x + dx];
        }
    }
}

int main()
{
    lina::ObservationGrid reference{}, image{};
    reference.fill({37, 37, 37});
    constexpr int x = 60, y = 62;
    for (int dy = -10; dy <= 9; ++dy) {
        for (int dx = -32; dx <= 1; ++dx) {
            unsigned block = (dx + 32) / 3 + 11 * ((dy + 10) / 3);
            block = (block ^ 0x9e3779b9U) * 0x85ebca6bU;
            block ^= block >> 16;
            const auto contrast = static_cast<uint8_t>(30 + block % 201U);
            reference[(y + dy) * width + x + dx] = {contrast, contrast, contrast};
        }
    }
    lina::NozzleTracker tracker;
    assert(!tracker.learn(image, x, y));
    assert(tracker.learn(reference, x, y));
    auto sample = tracker.locate(reference, x, y, false);
    assert(sample.state == NozzleState::found && sample.x == x && sample.y == y);

    constexpr int moved_x = 86, moved_y = 48;
    // Restore only the learned probes and change the entire area outside the connector.
    const auto learned = tracker.signature();
    lina::NozzleTracker restored;
    assert(restored.restore(learned));
    const auto hint = restored.training_hint();
    assert(hint.state == NozzleState::searching && hint.x == x && hint.y == y);
    auto older = learned;
    older.position_hint = 0;
    assert(restored.restore(older));
    assert(restored.training_hint().state == NozzleState::unavailable);
    auto invalid = learned;
    invalid.position_hint = 0xffff;
    assert(!restored.restore(invalid));
    invalid = learned;
    invalid.probes[0].section = 7;
    assert(!restored.restore(invalid));
    assert(restored.restore(learned));
    image.fill({116, 163, 215});
    copy_connector(reference, x, y, image, moved_x, moved_y);
    sample = restored.locate(image, -1, -1, true);
    assert(sample.state == NozzleState::found && sample.x == moved_x && sample.y == moved_y);
    for (int dy = -10; dy <= 9; ++dy) {
        for (int dx = -8; dx <= 5; ++dx) {
            image[(moved_y + dy) * width + moved_x + dx] = {120, 151, 183};
        }
    }
    sample = restored.locate(image, moved_x, moved_y, false);
    assert(sample.state == NozzleState::found && std::abs(sample.x - moved_x) <= 1 &&
           std::abs(sample.y - moved_y) <= 1);

    image.fill({120, 151, 183});
    assert(tracker.locate(image, moved_x, moved_y, true).state == NozzleState::missing);
    copy_connector(reference, x, y, image, 90, 46);
    copy_connector(reference, x, y, image, 124, 82);
    assert(tracker.locate(image, x, y, true).state == NozzleState::ambiguous);
    std::puts("PASS: stored connector signature, changed background after relocation, partial cover, full cover, and ambiguous match");
}
