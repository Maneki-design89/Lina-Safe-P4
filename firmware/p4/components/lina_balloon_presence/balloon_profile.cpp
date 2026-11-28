#include "balloon_profile.hpp"
#include "balloon_observer.h"

#include <cstddef>
#include <cstdio>
#include <unistd.h>

namespace lina {
namespace {

constexpr const char *slots[] = {
    "/spiffs/" LINA_PROFILE_PRIVATE_PREFIX "a.bin",
    "/spiffs/" LINA_PROFILE_PRIVATE_PREFIX "b.bin"
};

constexpr uint32_t magic = 0x4C4E4152;
constexpr uint32_t version = 2;

struct Record {
    uint32_t magic, version, generation, checksum;
    NozzleSignature signature;
};
static_assert(sizeof(NozzleSignature) == 436);
static_assert(sizeof(Record) == 452 && offsetof(Record, checksum) == 12);

uint32_t update_checksum(uint32_t crc, const void *data, size_t size)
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

uint32_t checksum(const Record &record)
{
    const uint32_t header = update_checksum(UINT32_MAX, &record, offsetof(Record, checksum));
    return update_checksum(header, &record.signature, sizeof(record.signature));
}

bool read_slot(const char *path, Record &record)
{
    std::FILE *file = std::fopen(path, "rb");
    if (!file) return false;

    const bool ok = std::fread(&record, sizeof(record), 1, file) == 1 &&
                    record.magic == magic && record.version == version && record.generation != 0 &&
                    std::fgetc(file) == EOF && !std::ferror(file) &&
                    record.checksum == checksum(record) && NozzleTracker::signature_valid(record.signature);
    std::fclose(file);
    return ok;
}

int latest_slot(Record &latest)
{
    int found = -1;
    for (int i = 0; i < 2; ++i) {
        Record record{};
        if (read_slot(slots[i], record) && (found < 0 || record.generation > latest.generation)) {
            latest = record;
            found = i;
        }
    }
    return found;
}

}

bool load_balloon_profile(NozzleSignature &signature)
{
    Record latest{};
    if (latest_slot(latest) < 0) return false;
    signature = latest.signature;
    return true;
}

bool save_balloon_profile(const NozzleSignature &signature)
{
    if (!NozzleTracker::signature_valid(signature)) return false;
    Record latest{};
    const int previous = latest_slot(latest);
    const char *target = slots[previous == 0 ? 1 : 0];
    if (latest.generation == UINT32_MAX) return false;
    Record record{magic, version, latest.generation + 1, 0, signature};
    record.checksum = checksum(record);

    std::FILE *file = std::fopen(target, "wb");
    if (!file) return false;
    const bool written = std::fwrite(&record, sizeof(record), 1, file) == 1 &&
                         std::fflush(file) == 0 && fsync(fileno(file)) == 0;
    const bool closed = std::fclose(file) == 0;
    Record verified{};
    return written && closed && read_slot(target, verified) &&
           verified.generation == record.generation && verified.checksum == record.checksum;
}

}
