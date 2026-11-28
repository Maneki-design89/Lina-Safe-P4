#include "balloon_profile.hpp"
#include "balloon_observer.h"

#include <algorithm>
#include <cstdio>
#include <unistd.h>

namespace lina {
namespace {

constexpr const char *slots[] = {
    "/spiffs/" LINA_PROFILE_PRIVATE_PREFIX "a.bin",
    "/spiffs/" LINA_PROFILE_PRIVATE_PREFIX "b.bin"
};

constexpr uint32_t magic = 0x4C4E4152;
constexpr uint32_t version = 1;

struct Record {
    uint32_t magic, version, generation;
    int16_t nozzle_x, nozzle_y, bed_left, bed_right;
    uint32_t checksum;
};
static_assert(sizeof(Record) == 24 && offsetof(Record, checksum) == 20);
static_assert(sizeof(ObservationGrid) == 160 * 120 * 3);

BalloonCalibration geometry_from(const Record &r)
{
    return {r.nozzle_x, r.nozzle_y, r.bed_left, r.bed_right};
}

uint32_t checksum(uint32_t crc, const void *data, size_t size)
{
    const auto *bytes = static_cast<const uint8_t *>(data);
    for (size_t i = 0; i < size; ++i) {
        crc ^= bytes[i];
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc >> 1) ^ ((uint32_t{0} - (crc & 1U)) & 0xEDB88320U);
        }
    }
    return crc;
}

bool read_slot(const char *path, Record &record, ObservationGrid *image)
{
    std::FILE *file = std::fopen(path, "rb");
    if (!file) return false;

    bool ok = std::fread(&record, sizeof(record), 1, file) == 1 &&
              record.magic == magic && record.version == version && record.generation != 0 &&
              BalloonPresence::calibration_valid(geometry_from(record));
    if (ok) {
        uint32_t crc = checksum(UINT32_MAX, &record, offsetof(Record, checksum));
        uint8_t buffer[512];
        size_t remaining = sizeof(ObservationGrid);
        auto *out = reinterpret_cast<uint8_t *>(image);
        while (remaining != 0) {
            const size_t chunk = std::min(remaining, sizeof(buffer));
            uint8_t *destination = out ? out + sizeof(ObservationGrid) - remaining : buffer;
            if (std::fread(destination, 1, chunk, file) != chunk) {
                ok = false;
                break;
            }
            crc = checksum(crc, destination, chunk);
            remaining -= chunk;
        }
        ok = ok && crc == record.checksum && std::fgetc(file) == EOF && !std::ferror(file);
    }
    std::fclose(file);
    return ok;
}

int latest_slot(Record &latest)
{
    int found = -1;
    for (int i = 0; i < 2; ++i) {
        Record record{};
        if (read_slot(slots[i], record, nullptr) && (found < 0 || record.generation > latest.generation)) {
            latest = record;
            found = i;
        }
    }
    return found;
}

}

bool load_balloon_profile(ObservationGrid &image, BalloonCalibration &geometry)
{
    Record record{};
    const int latest = latest_slot(record);
    if (latest < 0 || !read_slot(slots[latest], record, &image)) return false;
    geometry = geometry_from(record);
    return true;
}

bool save_balloon_profile(const ObservationGrid &image, const BalloonCalibration &geometry)
{
    if (!BalloonPresence::calibration_valid(geometry)) return false;
    Record latest{};
    const int previous = latest_slot(latest);
    const char *target = slots[previous == 0 ? 1 : 0];
    if (latest.generation == UINT32_MAX) return false;
    Record record{magic, version, latest.generation + 1,
                  static_cast<int16_t>(geometry.nozzle_x), static_cast<int16_t>(geometry.nozzle_y),
                  static_cast<int16_t>(geometry.bed_left), static_cast<int16_t>(geometry.bed_right), 0};
    record.checksum = checksum(checksum(UINT32_MAX, &record, offsetof(Record, checksum)), image.data(), sizeof(image));

    std::FILE *file = std::fopen(target, "wb");
    if (!file) return false;
    const bool written = std::fwrite(&record, sizeof(record), 1, file) == 1 &&
                         std::fwrite(image.data(), sizeof(image), 1, file) == 1 &&
                         std::fflush(file) == 0 && fsync(fileno(file)) == 0;
    const bool closed = std::fclose(file) == 0;
    Record verified{};
    return written && closed && read_slot(target, verified, nullptr) &&
           verified.generation == record.generation && verified.checksum == record.checksum;
}

}
