#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define LINA_PROFILE_PRIVATE_PREFIX ".lina-reference-"

typedef struct {
    const char *state;
    int camera;
    uint64_t session, sequence;
    int64_t age_us, decode_us, detection_us, processing_us;
    unsigned decode_errors, busy_skips;
    int x, y, width, height;
    unsigned area;
    unsigned fill_diameter_grid, fill_threshold_grid;
    bool present, anchored_present;
    const char *nozzle_state;
    bool reference_saved;
    int nozzle_x, nozzle_y;
} balloon_observer_status_t;

/* Call once after mounting storage and before accepting calibration requests. */
void balloon_observer_boot(void (*set_autonomous)(bool));

/* Configure from the HTTP server task. The next valid frame becomes the reference. */
esp_err_t balloon_observer_reference(int camera, uint64_t session, int x, int y, int bed_left, int bed_right);
balloon_observer_status_t balloon_observer_status(void);
void balloon_observer_frame(int camera, uint64_t session, uint64_t sequence, const uint8_t *jpeg, size_t length, int64_t received_us, bool autonomous);
void balloon_observer_gap(int camera, uint64_t session, bool stream_ended);

#ifdef __cplusplus
}
#endif
