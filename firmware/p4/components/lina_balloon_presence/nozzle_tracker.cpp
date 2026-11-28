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
    signature_ = {};
    NozzleSignature learned;
    if (x < 15 || x + 2 >= observation_width || y < 10 || y + 10 >= observation_height) {
        return false;
    }

    learned.position_hint = (y + 1) * 256 + x + 1;

    // Take contrasting pairs on the hardware side of the marked joint. Split
    // the training region so a single bright edge cannot furnish all probes.
    std::array<unsigned, 6> per_region{};
    for (unsigned region = 0; region < per_region.size(); ++region) {
        std::array<NozzleProbe, 64> choices{};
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
                        choices[used++] = {static_cast<int16_t>(ax), static_cast<int16_t>(ay),
                                           static_cast<int16_t>(bx), static_cast<int16_t>(by),
                                           static_cast<int16_t>(difference),
                                           static_cast<int16_t>(region % 3)};
                    }
                }
            }
        }
        std::sort(choices.begin(), choices.begin() + used, [](const NozzleProbe &a, const NozzleProbe &b) {
            return std::abs(a.contrast) > std::abs(b.contrast);
        });
        per_region[region] = std::min(used, 6U);
        for (unsigned i = 0; i < per_region[region]; ++i) {
            learned.probes[learned.count++] = choices[i];
        }
    }
    return restore(learned);
}

bool NozzleTracker::signature_valid(const NozzleSignature &signature)
{
    if (signature.count < 12 || signature.count > signature.probes.size()) return false;
    const int x = (signature.position_hint & 255) - 1;
    const int y = (signature.position_hint >> 8) - 1;
    if (signature.position_hint && (x < 0 || x >= observation_width || y < 0 || y >= observation_height)) {
        return false;
    }
    std::array<unsigned, 6> support{};
    for (unsigned i = 0; i < signature.count; ++i) {
        const auto &p = signature.probes[i];
        if (p.ax < -32 || p.ax > 1 || p.bx < -32 || p.bx > 1 ||
            p.ay < -10 || p.ay > 8 || p.by < -10 || p.by > 8 ||
            p.section < 0 || p.section > 2 || std::abs(p.contrast) < 16 || std::abs(p.contrast) > 255) {
            return false;
        }
        const int distance = std::abs(p.ax - p.bx) + std::abs(p.ay - p.by);
        if (distance != 4 || (p.ax != p.bx && p.ay != p.by)) return false;
        const int section = ((p.ax + p.bx) / 2 + 30) / 10;
        if (section != p.section) return false;
        const int side = p.ay + p.by < 0 ? 0 : 3;
        ++support[side + p.section];
    }
    return std::count_if(support.begin(), support.end(), [](unsigned n) { return n >= 2; }) >= 3;
}

bool NozzleTracker::restore(const NozzleSignature &signature)
{
    if (!signature_valid(signature)) {
        signature_ = {};
        return false;
    }
    for (unsigned i = 0; i < signature.count; ++i) {
        const auto &p = signature.probes[i];
        for (unsigned variant = 0; variant < variant_count; ++variant) {
            const auto [c, s] = transforms[variant];
            patterns_[variant].probes[i] = {
                static_cast<int16_t>(rounded(c * p.ax - s * p.ay)),
                static_cast<int16_t>(rounded(s * p.ax + c * p.ay)),
                static_cast<int16_t>(rounded(c * p.bx - s * p.by)),
                static_cast<int16_t>(rounded(s * p.bx + c * p.by)), p.contrast, p.section};
        }
    }
    signature_ = signature;
    return true;
}

int NozzleTracker::score(const ObservationGrid &image, const Pattern &pattern, int x, int y) const
{
    std::array<int, 3> quality{};
    std::array<int, 3> capacity{};
    for (unsigned i = 0; i < signature_.count; ++i) {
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

NozzleObservation NozzleTracker::training_hint() const
{
    if (!signature_.position_hint) return {};
    return {NozzleState::searching, (signature_.position_hint & 255) - 1,
            (signature_.position_hint >> 8) - 1};
}

NozzleObservation NozzleTracker::locate(const ObservationGrid &image, int hint_x, int hint_y, bool search_all,
                                        int local_radius) const
{
    if (!signature_.count) return {};
    struct Candidate { int x = 0, y = 0, value = 0; unsigned variant = 0; };
    const auto distance = [](const Candidate &a, const Candidate &b) {
        return std::max(std::abs(a.x - b.x), std::abs(a.y - b.y));
    };
    Candidate best;
    const auto consider = [&](int x, int y, unsigned variant, Candidate &first) {
        const int value = score(image, patterns_[variant], x, y);
        if (value > first.value) first = {x, y, value, variant};
    };

    const int x0 = search_all ? 0 : std::max(0, hint_x - local_radius);
    const int x1 = search_all ? observation_width - 1 : std::min(observation_width - 1, hint_x + local_radius);
    const int y0 = search_all ? 0 : std::max(0, hint_y - local_radius);
    const int y1 = search_all ? observation_height - 1 : std::min(observation_height - 1, hint_y + local_radius);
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

    // A far, similarly plausible candidate makes a wider search unusable.
    if (search_all || local_radius > 8) {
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
    constexpr int scale[] = {100, 75, 125};
    return {NozzleState::found, best.x, best.y, scale[best.variant / 5]};
}

}
