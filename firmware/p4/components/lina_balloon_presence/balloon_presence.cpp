#include "balloon_presence.hpp"

#include <algorithm>
#include <cstdlib>

namespace lina {
namespace {
constexpr unsigned frame_width = 640;
constexpr unsigned frame_height = 480;
constexpr unsigned bytes_per_row = frame_width * 3;
constexpr unsigned minimum_area = 340;
constexpr int anchor_radius = 8;
constexpr uint64_t maximum_gap_us = 500000;
constexpr uint64_t minimum_confirmation_time_us = 120000;

bool overlaps(const BalloonObservation &a, const BalloonObservation &b)
{
    const int w = std::min(a.x + a.width, b.x + b.width) - std::max(a.x, b.x);
    const int h = std::min(a.y + a.height, b.y + b.height) - std::max(a.y, b.y);
    return w > 0 && h > 0 && 4 * w * h >= std::min(a.width * a.height, b.width * b.height);
}
}

bool BalloonPresence::frame_valid(const BalloonFrame &frame)
{
    return frame.bgr && frame.width == frame_width && frame.height == frame_height &&
           frame.stride >= bytes_per_row && frame.size >= bytes_per_row &&
           (frame.size - bytes_per_row) / frame.stride >= frame_height - 1;
}

void BalloonPresence::sample(const BalloonFrame &frame, std::array<Color, cells> &grid)
{
    // Four points per 4 x 4 block leave bounded work on the P4.
    for (int y = 0; y < height; ++y) {
        const auto *a = frame.bgr + (4 * y + 1) * frame.stride;
        const auto *b = a + 2 * frame.stride;
        for (int x = 0; x < width; ++x) {
            const int offset = (4 * x + 1) * 3;
            for (int c = 0; c < 3; ++c) {
                grid[y * width + x][c] =
                    (a[offset + c] + a[offset + 6 + c] + b[offset + c] + b[offset + 6 + c] + 2) / 4;
            }
        }
    }
}

int BalloonPresence::bed_at(int x) const
{
    return calibration_.bed_left +
           (calibration_.bed_right - calibration_.bed_left) * x / (width - 1);
}

bool BalloonPresence::nozzle_in_grid(int x, int y)
{
    return x >= 15 && x < width - 2 && y >= 10 && y < height - 10;
}

bool BalloonPresence::calibration_valid(const BalloonCalibration &geometry)
{
    if (geometry.nozzle_x < 0 || geometry.nozzle_x >= width ||
        geometry.nozzle_y < 35 || geometry.nozzle_y >= height ||
        geometry.bed_left <= 30 || geometry.bed_left > height ||
        geometry.bed_right <= 30 || geometry.bed_right > height) {
        return false;
    }
    const int bed = geometry.bed_left +
                    (geometry.bed_right - geometry.bed_left) * geometry.nozzle_x / (width - 1);
    return geometry.nozzle_y < bed;
}

bool BalloonPresence::calibrate(const BalloonFrame &frame, const BalloonCalibration &geometry)
{
    calibrated_ = false;
    reset_sequence();
    if (!frame_valid(frame)) return false;

    nozzle_mode_ = geometry.bed_left == 0 && geometry.bed_right == 0;
    if (nozzle_mode_) {
        if (!nozzle_in_grid(geometry.nozzle_x, geometry.nozzle_y)) return false;
        sample(frame, current_);
        calibrated_ = nozzle_tracker_.learn(current_, geometry.nozzle_x, geometry.nozzle_y);
        if (calibrated_) previous_nozzle_ = {NozzleState::found, geometry.nozzle_x, geometry.nozzle_y};
    } else if (calibration_valid(geometry)) {
        sample(frame, reference_);
        calibration_ = geometry;
        calibrated_ = true;
    }
    return calibrated_;
}

bool BalloonPresence::restore_nozzle(const NozzleSignature &signature)
{
    reset_sequence();
    nozzle_mode_ = true;
    calibrated_ = nozzle_tracker_.restore(signature);
    return calibrated_;
}

void BalloonPresence::reset_presence()
{
    previous_ = {};
    consecutive_ = 0;
}

void BalloonPresence::invalidate()
{
    reset_presence();
    reset_fill();
    previous_nozzle_ = {};
    next_global_search_us_ = 0;
    nozzle_frames_ = 0;
}

void BalloonPresence::reset_sequence()
{
    last_sequence_ = 0;
    last_received_us_ = 0;
    invalidate();
}

NozzleObservation BalloonPresence::track_nozzle(uint64_t received_us)
{
    // An old position is only a search hint. After a miss, two fresh
    // compatible observations are required again.
    const bool had_position = previous_nozzle_.state == NozzleState::found;
    const int x = had_position ? previous_nozzle_.x : -1;
    const int y = had_position ? previous_nozzle_.y : -1;
    auto result = had_position ? nozzle_tracker_.locate(current_, x, y, false) :
                                 NozzleObservation{NozzleState::searching};
    if (result.state != NozzleState::found && received_us >= next_global_search_us_) {
        // Rate-limit the wider search without delaying the local follow-up.
        next_global_search_us_ = received_us + 200000;
        result = nozzle_tracker_.locate(current_, x, y, true);
    }
    if (result.state != NozzleState::found) {
        nozzle_frames_ = 0;
        return result;
    }
    if (!had_position || std::max(std::abs(result.x - x), std::abs(result.y - y)) > 4) {
        nozzle_frames_ = 0;
    }
    previous_nozzle_ = result;
    if (nozzle_frames_ < 2) ++nozzle_frames_;
    return nozzle_frames_ >= 2 ? result : NozzleObservation{NozzleState::searching};
}

void BalloonPresence::reset_fill()
{
    previous_fill_ = {};
    last_fill_us_ = seed_started_us_ = threshold_since_us_ = 0;
    seed_diameter_ = seed_frames_ = growth_peak_ = growth_steps_ = threshold_frames_ = 0;
    fill_scale_percent_ = 100;
    fill_confirmed_ = false;
}

BalloonObservation BalloonPresence::find_fill_candidate(const NozzleObservation &nozzle) const
{
    // The outline and its interior are compared in the same frame. Only the
    // recently observed connector fixes the search region.
    constexpr int circle[][2] = {
        {100,0}, {92,38}, {71,71}, {38,92}, {0,100}, {-38,92}, {-71,71}, {-92,38},
        {-100,0}, {-92,-38}, {-71,-71}, {-38,-92}, {0,-100}, {38,-92}, {71,-71}, {92,-38},
    };
    const auto contrast = [](const Color &a, const Color &b) {
        int difference = 0;
        for (int c = 0; c < 3; ++c) difference += std::abs(a[c] - b[c]);
        return difference;
    };

    int best = 0, best_continuous = 0;
    BalloonObservation compatible{BalloonState::nozzle_only};
    BalloonObservation found{BalloonState::nozzle_only};
    found.nozzle = nozzle;
    for (int radius = 7; radius <= 46; ++radius) {
        const int inside = radius - 3, outside = radius + 3;
        const int step = std::max(2, radius / 6);
        for (int x = nozzle.x + radius / 2; x <= nozzle.x + radius + radius / 4; x += step) {
            for (int y = nozzle.y - radius * 3 / 4; y <= nozzle.y + radius * 3 / 4; y += step) {
                if (x < outside || x >= width - outside || y < outside || y >= height - outside) continue;
                const int dx = x - nozzle.x, dy = y - nozzle.y;
                if (dx * dx + dy * dy < 3 * radius * radius / 8 ||
                    dx * dx + dy * dy > 7 * radius * radius / 4) continue;
                const auto &middle = current_[y * width + x];
                std::array<unsigned, 4> support{};
                int score = 0;
                for (unsigned i = 0; i < std::size(circle); ++i) {
                    const auto [u, v] = circle[i];
                    const auto &inner = current_[(y + v * inside / 100) * width + x + u * inside / 100];
                    const auto &outer = current_[(y + v * outside / 100) * width + x + u * outside / 100];
                    const int edge = contrast(inner, outer);
                    const int roughness = contrast(inner, middle);
                    if (edge >= 58 && roughness <= std::max(edge, 114)) {
                        ++support[i / 4];
                        score += std::min(edge, 230) - roughness / 4;
                    }
                }
                const unsigned hits = support[0] + support[1] + support[2] + support[3];
                if (hits < 11 || *std::min_element(support.begin(), support.end()) < 2) continue;
                const BalloonObservation candidate{
                    BalloonState::candidate, x - radius, y - radius, 2 * radius, 2 * radius,
                    314U * static_cast<unsigned>(radius * radius) / 100U, nozzle,
                    static_cast<unsigned>(200 * radius / nozzle.scale_percent)};
                if (score > best) {
                    best = score;
                    found = candidate;
                }
                if (seed_frames_ >= 3 && score > best_continuous) {
                    auto prior = previous_fill_;
                    prior.x += nozzle.x - prior.nozzle.x;
                    prior.y += nozzle.y - prior.nozzle.y;
                    const int change = candidate.width - prior.width;
                    if (std::abs(change) <= std::max(8, prior.width / 5) && overlaps(prior, candidate)) {
                        best_continuous = score;
                        compatible = candidate;
                    }
                }
            }
        }
    }
    return best_continuous >= best * 3 / 4 && best_continuous != 0 ? compatible : found;
}

BalloonObservation BalloonPresence::track_fill(const NozzleObservation &nozzle, uint64_t received_us)
{
    constexpr unsigned seed_limit = minimum_fill_diameter_grid - 8;
    // A short visual obstruction can preserve the track of a confirmed fill,
    // but it never preserves the reported measurement.
    const uint64_t maximum_outline_gap_us = fill_confirmed_ ? 1000000 : 400000;
    if (last_fill_us_ && received_us - last_fill_us_ > maximum_outline_gap_us) reset_fill();

    if (nozzle.state != NozzleState::found) {
        threshold_frames_ = 0;
        BalloonObservation result{BalloonState::nozzle_required};
        result.nozzle = nozzle;
        return result;
    }

    auto body = find_fill_candidate(nozzle);
    if (body.state != BalloonState::candidate) {
        threshold_frames_ = 0;
        return body;
    }

    const unsigned diameter = body.width;
    if (last_fill_us_) {
        // Compare in connector-relative coordinates so modest motion of the
        // assembly does not look like a different balloon entering the scene.
        auto previous = previous_fill_;
        previous.x += nozzle.x - previous.nozzle.x;
        previous.y += nozzle.y - previous.nozzle.y;
        const unsigned recent = previous.width;
        if (!overlaps(previous, body) || diameter > recent + std::max(10U, recent / 3) ||
            recent > diameter + std::max(12U, diameter / 2)) {
            reset_fill();
        }
    }
    if (body.fill_diameter_grid <= seed_limit) {
        if (!seed_started_us_) {
            seed_started_us_ = received_us;
            seed_diameter_ = growth_peak_ = diameter;
            fill_scale_percent_ = nozzle.scale_percent;
        } else if (diameter < seed_diameter_) {
            seed_diameter_ = diameter;
        }
        if (seed_frames_ < 3) ++seed_frames_;
    }
    if (seed_frames_ >= 3 && diameter >= growth_peak_ + 3 &&
        received_us - seed_started_us_ >= minimum_confirmation_time_us) {
        growth_peak_ = diameter;
        ++growth_steps_;
    }
    previous_fill_ = body;
    last_fill_us_ = received_us;
    if (seed_started_us_) body.fill_diameter_grid = diameter * 100 / fill_scale_percent_;

    if (body.fill_diameter_grid >= minimum_fill_diameter_grid && seed_frames_ >= 3 &&
        diameter >= seed_diameter_ + 10 && growth_steps_ >= 2) {
        if (threshold_frames_ == 0) threshold_since_us_ = received_us;
        if (threshold_frames_ < 3) ++threshold_frames_;
        if (threshold_frames_ >= 3 && received_us - threshold_since_us_ >= minimum_confirmation_time_us) {
            body.state = BalloonState::present;
            fill_confirmed_ = true;
        }
    } else {
        threshold_frames_ = 0;
    }
    return body;
}

void BalloonPresence::create_mask()
{
    // The upper background strip is outside the nozzle region. Its median
    // compensates for modest whole-frame exposure shifts without a color preset.
    std::array<std::array<uint16_t, 511>, 3> histograms{};
    for (int i = 8 * width; i < 30 * width; ++i) {
        for (int c = 0; c < 3; ++c) {
            ++histograms[c][255 + current_[i][c] - reference_[i][c]];
        }
    }
    constexpr unsigned middle = (30 - 8) * width / 2;
    std::array<int, 3> shift{};
    for (int c = 0; c < 3; ++c) {
        unsigned count = 0;
        for (int bin = 0; bin < 511; ++bin) {
            count += histograms[c][bin];
            if (count > middle) {
                shift[c] = bin - 255;
                break;
            }
        }
    }

    mask_.fill(0);
    const int top = std::max(10, calibration_.nozzle_y - 65);
    const int left = std::max(0, calibration_.nozzle_x - 20);
    for (int x = left; x < width; ++x) {
        const int bottom = bed_at(x) - 1;
        for (int y = top; y < bottom; ++y) {
            const int i = y * width + x;
            const int db = current_[i][0] - reference_[i][0] - shift[0];
            const int dg = current_[i][1] - reference_[i][1] - shift[1];
            const int dr = current_[i][2] - reference_[i][2] - shift[2];
            mask_[i] = (db + dg + dr >= 45) &&
                       (std::max({std::abs(db), std::abs(dg), std::abs(dr)}) >= 25);
        }
    }

    // Open with a 3 x 3 kernel to remove narrow edges and isolated noise.
    eroded_.fill(0);
    for (int y = 1; y < height - 1; ++y) {
        for (int x = 1; x < width - 1; ++x) {
            const int i = y * width + x;
            if (mask_[i] && mask_[i - 1] && mask_[i + 1] &&
                mask_[i - width - 1] && mask_[i - width] && mask_[i - width + 1] &&
                mask_[i + width - 1] && mask_[i + width] && mask_[i + width + 1]) {
                eroded_[i] = 1;
            }
        }
    }
    mask_.fill(0);
    for (int y = 1; y < height - 1; ++y) {
        for (int x = 1; x < width - 1; ++x) {
            const int i = y * width + x;
            if (eroded_[i]) {
                for (int dy = -1; dy <= 1; ++dy) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        mask_[i + dy * width + dx] = 1;
                    }
                }
            }
        }
    }
}

BalloonObservation BalloonPresence::find_candidate()
{
    BalloonObservation found{BalloonState::no_candidate};
    for (int origin = 0; origin < cells; ++origin) {
        if (!mask_[origin]) {
            continue;
        }
        int x0 = width, x1 = 0, y0 = height, y1 = 0;
        bool near_nozzle = false;
        unsigned count = 0;
        auto visit = [&](int p) {
            if (mask_[p]) {
                mask_[p] = 0;
                queue_[count++] = static_cast<uint16_t>(p);
            }
        };
        visit(origin);
        for (unsigned n = 0; n < count; ++n) {
            const int p = queue_[n];
            const int x = p % width, y = p / width;
            x0 = std::min(x0, x);
            x1 = std::max(x1, x);
            y0 = std::min(y0, y);
            y1 = std::max(y1, y);
            const int dx = calibration_.nozzle_x - x, dy = calibration_.nozzle_y - y;
            near_nozzle |= dx * dx + dy * dy <= anchor_radius * anchor_radius;
            if (x > 0) visit(p - 1);
            if (x < width - 1) visit(p + 1);
            if (y > 0) visit(p - width);
            if (y < height - 1) visit(p + width);
        }
        const int w = x1 - x0 + 1, h = y1 - y0 + 1;
        if (count < minimum_area || !near_nozzle || x1 == width - 1 ||
            w < 8 || h < 8 || 5 * h <= 2 * w || 2 * h >= 5 * w ||
            100 * count < static_cast<unsigned>(38 * w * h)) {
            continue;
        }
        if (found.state == BalloonState::candidate) {
            return {BalloonState::ambiguous};
        }
        found = {BalloonState::candidate, x0, y0, w, h, count};
    }
    return found;
}

BalloonObservation BalloonPresence::observe(const BalloonFrame &frame, uint64_t sequence, uint64_t received_us)
{
    if (!calibrated_) {
        return {};
    }
    if (!frame_valid(frame) || sequence <= last_sequence_ ||
        (last_sequence_ != 0 && received_us <= last_received_us_)) {
        invalidate();
        return {BalloonState::invalid_frame};
    }
    if (last_sequence_ != 0 && received_us - last_received_us_ > maximum_gap_us) {
        invalidate();
    }
    last_sequence_ = sequence;
    last_received_us_ = received_us;

    sample(frame, current_);
    if (nozzle_mode_) return track_fill(track_nozzle(received_us), received_us);

    create_mask();
    BalloonObservation current = find_candidate();
    if (current.state != BalloonState::candidate) {
        reset_presence();
        return current;
    }
    if (consecutive_ == 0 || !overlaps(previous_, current)) {
        consecutive_ = 1;
        first_candidate_us_ = received_us;
    } else if (consecutive_ < 3) {
        ++consecutive_;
    }
    previous_ = current;
    if (consecutive_ >= 3 && received_us - first_candidate_us_ >= minimum_confirmation_time_us) {
        current.state = BalloonState::present;
    }
    return current;
}
}
