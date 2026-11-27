#include "lina_mjpeg_frame.h"

#include <assert.h>
#include <stdio.h>

/* JPEG envelope only. The scan is deliberately not a decodable image. */
static const uint8_t frame[] = {
    0xff, 0xd8,
    0xff, 0xdb, 0x00, 0x43, 0x00,
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    0xff, 0xc0, 0x00, 0x0b, 0x08, 0x01, 0xe0, 0x02, 0x80, 0x01, 0x01, 0x11, 0x00,
    0xff, 0xda, 0x00, 0x08, 0x01, 0x01, 0x00, 0x00, 0x3f, 0x00,
    0x01,
    0xff, 0xd9,
};

int main(void)
{
    enum { WIDTH = 640, HEIGHT = 480 };
    assert(lina_mjpeg_envelope_ok(frame, sizeof(frame), sizeof(frame), WIDTH, HEIGHT));
    assert(!lina_mjpeg_envelope_ok(NULL, sizeof(frame), sizeof(frame), WIDTH, HEIGHT));
    assert(!lina_mjpeg_envelope_ok(frame, sizeof(frame), sizeof(frame) - 1, WIDTH, HEIGHT));
    assert(!lina_mjpeg_envelope_ok(frame, sizeof(frame), sizeof(frame), WIDTH + 1, HEIGHT));
    assert(!lina_mjpeg_envelope_ok(frame, sizeof(frame), sizeof(frame), WIDTH, HEIGHT + 1));

    for (size_t length = 0; length < sizeof(frame); ++length) {
        assert(!lina_mjpeg_envelope_ok(frame, length, sizeof(frame), WIDTH, HEIGHT));
    }

    uint8_t malformed[sizeof(frame)];
    for (size_t i = 0; i < sizeof(frame); ++i) {
        malformed[i] = frame[i];
    }
    malformed[4] = 0xff;  /* Quantization segment overflows the frame. */
    assert(!lina_mjpeg_envelope_ok(malformed, sizeof(malformed), sizeof(malformed), WIDTH, HEIGHT));
    malformed[4] = frame[4];
    malformed[72] = 0xc2;  /* Unsupported progressive SOF. */
    assert(!lina_mjpeg_envelope_ok(malformed, sizeof(malformed), sizeof(malformed), WIDTH, HEIGHT));

    const uint8_t markers_only[] = {0xff, 0xd8, 0xff, 0xd9};
    assert(!lina_mjpeg_envelope_ok(markers_only, sizeof(markers_only), sizeof(markers_only), WIDTH, HEIGHT));

    assert(lina_frame_timestamp_fresh(0, 0));
    assert(lina_frame_timestamp_fresh(100, 100 + LINA_FRAME_DIAGNOSTIC_MAX_AGE_US));
    assert(!lina_frame_timestamp_fresh(100, 101 + LINA_FRAME_DIAGNOSTIC_MAX_AGE_US));
    assert(!lina_frame_timestamp_fresh(100, 99));
    assert(!lina_frame_timestamp_fresh(-1, INT64_MAX));
    puts("PASS: MJPEG envelope, dimensions, truncation, malformed headers and diagnostic freshness.");
    return 0;
}
