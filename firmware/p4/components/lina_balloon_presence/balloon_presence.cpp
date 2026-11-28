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
    return x >= 0 && x < width && y >= 35 && y < height;
}

bool BalloonPresence::calibration_valid(const BalloonCalibration &geometry)
{
    if (!nozzle_in_grid(geometry.nozzle_x, geometry.nozzle_y) ||
        geometry.bed_left <= 30 || geometry.bed_left > height ||
        geometry.bed_right <= 30 || geometry.bed_right > height) {
        return false;
    }
    const int bed = geometry.bed_left +
                    (geometry.bed_right - geometry.bed_left) * geometry.nozzle_x / (width - 1);
    return geometry.nozzle_y < bed;
}

bool BalloonPresence::calibrate(const BalloonFrame &reference, const BalloonCalibration &geometry)
{
    calibrated_ = false;
    reset_sequence();
    reference_dx_ = reference_dy_ = 0;
    relocated_view_ = false;
    if (!frame_valid(reference)) {
        return false;
    }
    sample(reference, reference_);
    calibration_ = geometry;
    automatic_geometry_ = geometry.bed_left == 0 && geometry.bed_right == 0;
    if (automatic_geometry_) {
        if (!nozzle_in_grid(geometry.nozzle_x, geometry.nozzle_y) ||
            !nozzle_tracker_.learn(reference_, geometry.nozzle_x, geometry.nozzle_y)) return false;
        const auto edge_score = [&](const BalloonCalibration &line) {
            if (!calibration_valid(line)) return 0;
            int score = 0, supported = 0, sampled = 0;
            for (int x = 8; x < width - 7; x += 8) {
                if (std::abs(x - geometry.nozzle_x) <= 12) continue;
                const int y = line.bed_left + (line.bed_right - line.bed_left) * x / (width - 1);
                const auto &above = reference_[(y - 3) * width + x];
                const auto &below = reference_[(y + 3) * width + x];
                int difference = 0;
                for (int c = 0; c < 3; ++c) difference += std::abs(above[c] - below[c]);
                score += std::min(difference, 270);
                supported += difference >= 105;
                ++sampled;
            }
            return supported * 10 >= sampled * 7 ? score : 0;
        };
        const auto search = [&](auto consider) {
            for (int left = std::max(31, geometry.nozzle_y - 4); left < height - 3; ++left) {
                for (int right = std::max(31, left - 24); right < std::min(height - 3, left + 15); ++right) {
                    if (consider(BalloonCalibration{geometry.nozzle_x, geometry.nozzle_y, left, right})) {
                        return true;
                    }
                }
            }
            return false;
        };
        int best = 0;
        search([&](const BalloonCalibration &line) {
            const int score = edge_score(line);
            if (score > best) {
                best = score;
                calibration_ = line;
            }
            return false;
        });
        if (!best || search([&](const BalloonCalibration &line) {
            // A clearly different line with almost as much support is ambiguous.
            const int difference = std::abs(line.bed_left - calibration_.bed_left) +
                                   std::abs(line.bed_right - calibration_.bed_right);
            return difference >= 20 && 100 * edge_score(line) >= 95 * best;
        })) return false;
    }
    if (!calibration_valid(calibration_)) return false;
    learned_geometry_ = calibration_;
    calibrated_ = true;
    return true;
}

bool BalloonPresence::restore_reference(const ObservationGrid &image, const BalloonCalibration &geometry)
{
    calibrated_ = false;
    reset_sequence();
    if (!calibration_valid(geometry) || !nozzle_tracker_.learn(image, geometry.nozzle_x, geometry.nozzle_y)) {
        return false;
    }
    reference_ = image;
    calibration_ = learned_geometry_ = geometry;
    automatic_geometry_ = calibrated_ = true;
    reference_dx_ = reference_dy_ = 0;
    relocated_view_ = false;
    return true;
}

void BalloonPresence::reset_presence()
{
    previous_ = {};
    consecutive_ = 0;
}

void BalloonPresence::invalidate()
{
    reset_presence();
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

NozzleObservation BalloonPresence::track_nozzle(uint64_t received_us, bool learned_view)
{
    const bool had_position = previous_nozzle_.state == NozzleState::found;
    const int hint_x = had_position ? previous_nozzle_.x : learned_geometry_.nozzle_x;
    const int hint_y = had_position ? previous_nozzle_.y : learned_geometry_.nozzle_y;
    auto result = nozzle_tracker_.locate(current_, hint_x, hint_y, false);
    if (!learned_view && !had_position) result = {NozzleState::missing};
    if (!learned_view && !relocated_view_) {
        next_global_search_us_ = 0;
        result = {NozzleState::missing};
        previous_nozzle_ = {};
        nozzle_frames_ = 0;
    }
    relocated_view_ = !learned_view;
    if (result.state != NozzleState::found && received_us >= next_global_search_us_) {
        // A full search after a large jump runs at most five times per second.
        next_global_search_us_ = received_us + 200000;
        result = nozzle_tracker_.locate(current_, hint_x, hint_y, true);
    }

    if (learned_view && result.state == NozzleState::found &&
        std::max(std::abs(result.x - learned_geometry_.nozzle_x),
                 std::abs(result.y - learned_geometry_.nozzle_y)) > 22) {
        result = {NozzleState::ambiguous};
    }
    if (result.state != NozzleState::found) {
        nozzle_frames_ = 0;
        return result;
    }
    const int distance = std::max(std::abs(result.x - previous_nozzle_.x),
                                  std::abs(result.y - previous_nozzle_.y));
    if (previous_nozzle_.state != NozzleState::found || distance > 4) nozzle_frames_ = 0;
    previous_nozzle_ = result;
    if (nozzle_frames_ < 2) ++nozzle_frames_;
    if (nozzle_frames_ < 2) return {NozzleState::searching};
    return result;
}

bool BalloonPresence::reference_matches(int dx, int dy) const
{
    // Sparse static background points are compared in the current crop
    // against their translated reference positions.
    const auto visit_background = [&](auto visit) {
        for (int y = 5; y < 54; y += 3) {
            if (y + dy < 0 || y + dy >= height) continue;
            for (int x = 2; x < width; x += 3) {
                if ((y < 28 || x < 23 || x > 136) && x + dx >= 0 && x + dx < width)
                    visit(y * width + x, (y + dy) * width + x + dx);
            }
        }
    };
    std::array<std::array<uint16_t, 511>, 3> histogram{};
    int count = 0;
    visit_background([&](int i, int current) {
        for (int c = 0; c < 3; ++c) {
            ++histogram[c][255 + current_[current][c] - reference_[i][c]];
        }
        ++count;
    });
    std::array<int, 3> shift{};
    for (int c = 0; c < 3; ++c) {
        int accumulated = 0;
        for (int bin = 0; bin < 511; ++bin) {
            accumulated += histogram[c][bin];
            if (accumulated > count / 2) {
                shift[c] = bin - 255;
                break;
            }
        }
    }
    int different = 0;
    visit_background([&](int i, int current) {
        int residual = 0;
        for (int c = 0; c < 3; ++c) {
            residual += std::abs(current_[current][c] - reference_[i][c] - shift[c]);
        }
        different += residual > 72;
    });
    return count >= 300 && different * 4 <= count;
}

void BalloonPresence::create_mask()
{
    // The upper background strip is outside the nozzle region. Its median
    // compensates for modest whole-frame exposure shifts without a color preset.
    std::array<std::array<uint16_t, 511>, 3> histograms{};
    const int x_min = std::max(0, reference_dx_);
    const int x_max = std::min(width, width + reference_dx_);
    const int y_min = std::max(0, reference_dy_);
    const int y_max = std::min(height, height + reference_dy_);
    unsigned sampled = 0;
    for (int y = std::max(y_min, 8 + reference_dy_); y < std::min(y_max, 30 + reference_dy_); ++y) {
        for (int x = x_min; x < x_max; ++x) {
            const int i = y * width + x;
            const int ref = (y - reference_dy_) * width + x - reference_dx_;
            for (int c = 0; c < 3; ++c) {
                ++histograms[c][255 + current_[i][c] - reference_[ref][c]];
            }
            ++sampled;
        }
    }
    const unsigned middle = sampled / 2;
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
    const int top = std::max({10, calibration_.nozzle_y - 65, y_min});
    const int left = std::max(x_min, calibration_.nozzle_x - 20);
    for (int x = left; x < x_max; ++x) {
        const int bottom = std::min(y_max, bed_at(x) - 1);
        for (int y = top; y < bottom; ++y) {
            const int i = y * width + x;
            const int ref = (y - reference_dy_) * width + x - reference_dx_;
            const int db = current_[i][0] - reference_[ref][0] - shift[0];
            const int dg = current_[i][1] - reference_[ref][1] - shift[1];
            const int dr = current_[i][2] - reference_[ref][2] - shift[2];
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

BalloonObservation BalloonPresence::find_candidate(const NozzleObservation &nozzle)
{
    BalloonObservation found{BalloonState::no_candidate};
    for (int origin = 0; origin < cells; ++origin) {
        if (!mask_[origin]) {
            continue;
        }
        int x0 = width, x1 = 0, y0 = height, y1 = 0;
        bool near_nozzle = false, near_detected_nozzle = false;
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
            if (nozzle.state == NozzleState::found) {
                const int detected_dx = nozzle.x - x, detected_dy = nozzle.y - y;
                near_detected_nozzle |= detected_dx * detected_dx + detected_dy * detected_dy
                                       <= anchor_radius * anchor_radius;
            }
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
        found = {BalloonState::candidate, x0, y0, w, h, count, nozzle, near_detected_nozzle};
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
    NozzleObservation nozzle;
    int dx = 0, dy = 0;
    calibration_ = learned_geometry_;
    if (automatic_geometry_) {
        const bool learned_view = reference_matches(0, 0);
        nozzle = track_nozzle(received_us, learned_view);
        if (!learned_view) {
            dx = nozzle.x - learned_geometry_.nozzle_x;
            dy = nozzle.y - learned_geometry_.nozzle_y;
            if (nozzle.state != NozzleState::found || !nozzle.translation_only || !reference_matches(dx, dy)) {
                reset_presence();
                BalloonObservation observation{BalloonState::view_changed};
                observation.nozzle = nozzle;
                return observation;
            }
            const int offset = dy - (learned_geometry_.bed_right - learned_geometry_.bed_left) * dx / (width - 1);
            calibration_ = {nozzle.x, nozzle.y, learned_geometry_.bed_left + offset,
                            learned_geometry_.bed_right + offset};
            if (!calibration_valid(calibration_)) {
                reset_presence();
                BalloonObservation observation{BalloonState::view_changed};
                observation.nozzle = nozzle;
                return observation;
            }
        }
    }
    if (dx != reference_dx_ || dy != reference_dy_) reset_presence();
    reference_dx_ = dx;
    reference_dy_ = dy;
    create_mask();
    BalloonObservation current = find_candidate(nozzle);
    current.nozzle = nozzle;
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
