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
    if (nozzle_mode_) {
        const auto nozzle = track_nozzle(received_us);
        BalloonObservation result{nozzle.state == NozzleState::found ? BalloonState::nozzle_only :
                                                                       BalloonState::nozzle_required};
        result.nozzle = nozzle;
        return result;
    }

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
