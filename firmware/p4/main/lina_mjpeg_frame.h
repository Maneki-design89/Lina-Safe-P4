#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Diagnostic freshness window. It is not an actuator threshold. */
#define LINA_FRAME_DIAGNOSTIC_MAX_AGE_US INT64_C(500000)

/* Checks a baseline JPEG envelope and the coded size. Does not decode pixels. */
bool lina_mjpeg_envelope_ok(const uint8_t *data, size_t length, size_t capacity,
                           unsigned expected_width, unsigned expected_height);

bool lina_frame_timestamp_fresh(int64_t received_us, int64_t now_us);
