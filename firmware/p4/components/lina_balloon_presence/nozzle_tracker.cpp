#include "nozzle_tracker.hpp"

#include <algorithm>
#include <cstdlib>

namespace lina {
namespace {

int luma(const ObservationGrid &image, int x, int y)
{
    const auto &pixel = image[y * observation_width + x];
    return (pixel[0] + 2 * pixel[1] + pixel[2]) / 4;
}

struct Transform {
    int cosine, sine;
};

// Fixed-point rotations (0 and +/- about 11 and 22 degrees) at three scales.
constexpr Transform transforms[] = {
    {100, 0}, {98, 19}, {98, -19}, {93, 37}, {93, -37},
    {75, 0}, {74, 14}, {74, -14}, {70, 28}, {70, -28},
    {125, 0}, {123, 24}, {123, -24}, {116, 46}, {116, -46},
};

int rounded(int hundredths)
{
    return (hundredths + (hundredths >= 0 ? 50 : -50)) / 100;
}

}

bool NozzleTracker::learn(const ObservationGrid &reference, int x, int y)
{
    count_ = 0;
    if (x < 15 || x + 2 >= observation_width || y < 10 || y + 10 >= observation_height) {
        return false;
    }

    // Take contrasting pairs on the hardware side of the marked joint. Split
    // the training region so a single bright edge cannot furnish all probes.
    std::array<unsigned, 6> per_region{};
    for (unsigned region = 0; region < per_region.size(); ++region) {
        std::array<Probe, 64> choices{};
        unsigned used = 0;
        const int x0 = -30 + static_cast<int>(region % 3) * 10;
        const int y0 = region < 3 ? -8 : 0;
        for (int dy = y0; dy < y0 + 8; dy += 2) {
            for (int dx = x0; dx < x0 + 10; dx += 2) {
                for (int axis = 0; axis < 2; ++axis) {
                    const int ax = dx - (axis == 0 ? 2 : 0);
                    const int ay = dy - (axis == 1 ? 2 : 0);
                    const int bx = dx + (axis == 0 ? 2 : 0);
                    const int by = dy + (axis == 1 ? 2 : 0);
                    if (x + ax < 0 || x + bx >= observation_width) continue;
                    const int difference = luma(reference, x + bx, y + by) - luma(reference, x + ax, y + ay);
                    if (std::abs(difference) >= 16) {
                        choices[used++] = {static_cast<int8_t>(ax), static_cast<int8_t>(ay),
                                           static_cast<int8_t>(bx), static_cast<int8_t>(by),
                                           static_cast<int16_t>(difference),
                                           static_cast<uint8_t>(region % 3)};
                    }
                }
            }
        }
        std::sort(choices.begin(), choices.begin() + used, [](const Probe &a, const Probe &b) {
            return std::abs(a.contrast) > std::abs(b.contrast);
        });
        per_region[region] = std::min(used, 6U);
        for (unsigned i = 0; i < per_region[region]; ++i) {
            const auto &p = choices[i];
            for (unsigned variant = 0; variant < variant_count; ++variant) {
                const auto [c, s] = transforms[variant];
                patterns_[variant].probes[count_] = {
                    static_cast<int8_t>(rounded(c * p.ax - s * p.ay)),
                    static_cast<int8_t>(rounded(s * p.ax + c * p.ay)),
                    static_cast<int8_t>(rounded(c * p.bx - s * p.by)),
                    static_cast<int8_t>(rounded(s * p.bx + c * p.by)), p.contrast, p.section};
            }
            ++count_;
        }
    }
    if (count_ < 12 || std::count_if(per_region.begin(), per_region.end(), [](unsigned n) { return n >= 2; }) < 3) {
        count_ = 0;
    }
    return count_ != 0;
}

int NozzleTracker::score(const ObservationGrid &image, const Pattern &pattern, int x, int y) const
{
    std::array<int, 3> quality{};
    std::array<int, 3> capacity{};
    for (unsigned i = 0; i < count_; ++i) {
        const auto &p = pattern.probes[i];
        capacity[p.section] += 4;
        const int ax = x + p.ax, ay = y + p.ay, bx = x + p.bx, by = y + p.by;
        if (ax < 0 || ax >= observation_width || ay < 0 || ay >= observation_height ||
            bx < 0 || bx >= observation_width || by < 0 || by >= observation_height) continue;
        const int difference = luma(image, bx, by) - luma(image, ax, ay);
        const int match = p.contrast >= 0 ? difference : -difference;
        const int target = std::abs(p.contrast);
        if (match >= std::max(9, target / 3)) {
            // Partial occlusion may lose a few probes. Preserve magnitude as
            // well as contrast polarity to disambiguate similar nearby edges.
            quality[p.section] += match <= target * 2 && match * 2 >= target ? 4 : 2;
        }
    }
    int best = 0;
    for (unsigned excluded = 0; excluded < quality.size(); ++excluded) {
        const unsigned a = (excluded + 1) % 3;
        const unsigned b = (excluded + 2) % 3;
        if (capacity[a] < 12 || capacity[b] < 12 ||
            quality[a] * 2 < capacity[a] || quality[b] * 2 < capacity[b]) continue;
        const int match = (quality[a] + quality[b]) * 100 / (capacity[a] + capacity[b]);
        best = std::max(best, match);
    }
    return best;
}

NozzleObservation NozzleTracker::locate(const ObservationGrid &image, int hint_x, int hint_y, bool search_all) const
{
    if (!count_) return {};
    struct Candidate { int x = 0, y = 0, value = 0; unsigned variant = 0; };
    const auto distance = [](const Candidate &a, const Candidate &b) {
        return std::max(std::abs(a.x - b.x), std::abs(a.y - b.y));
    };
    Candidate best;
    const auto consider = [&](int x, int y, unsigned variant, Candidate &first) {
        const int value = score(image, patterns_[variant], x, y);
        if (value > first.value) first = {x, y, value, variant};
    };

    const int x0 = search_all ? 0 : std::max(0, hint_x - 8);
    const int x1 = search_all ? observation_width - 1 : std::min(observation_width - 1, hint_x + 8);
    const int y0 = search_all ? 0 : std::max(0, hint_y - 8);
    const int y1 = search_all ? observation_height - 1 : std::min(observation_height - 1, hint_y + 8);
    // Test the last position first so a score tie cannot make a stationary
    // connector drift. Use a coarse search, then refine around its best match.
    if (hint_x >= 0 && hint_x < observation_width && hint_y >= 0 && hint_y < observation_height) {
        consider(hint_x, hint_y, 0, best);
    }
    const int step = search_all ? 2 : 1;
    for (int y = y0; y <= y1; y += step) {
        for (int x = x0; x <= x1; x += step) {
            for (unsigned variant = 0; variant < variant_count; ++variant)
                consider(x, y, variant, best);
        }
    }
    if (search_all) {
        const Candidate coarse = best;
        for (int y = std::max(0, coarse.y - 2); y <= std::min(observation_height - 1, coarse.y + 2); ++y) {
            for (int x = std::max(0, coarse.x - 2); x <= std::min(observation_width - 1, coarse.x + 2); ++x) {
                for (unsigned variant = 0; variant < variant_count; ++variant)
                    consider(x, y, variant, best);
            }
        }
    }
    if (best.value < (search_all ? 78 : 60)) return {NozzleState::missing};

    // A far, similarly plausible candidate makes the global match unusable.
    if (search_all) {
        Candidate competitor;
        for (int y = y0; y <= y1; y += step) {
            for (int x = x0; x <= x1; x += step) {
                if (distance(best, {x, y}) < 10) continue;
                for (unsigned variant = 0; variant < variant_count; ++variant)
                    consider(x, y, variant, competitor);
            }
        }
        if (competitor.value >= best.value - 8) return {NozzleState::ambiguous};
    }
    return {NozzleState::found, best.x, best.y, best.variant == 0};
}

}
