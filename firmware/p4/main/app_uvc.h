/*
 * SPDX-FileCopyrightText: 2024-2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include "esp_err.h"
#include "usb/uvc_host.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int width;
    int height;
} uvc_resolution_t;

typedef struct {
    int index;
    bool if_streaming;
    int active_resolution;
    int resolution_count;
    uvc_resolution_t resolution[];
} uvc_dev_info_t;

esp_err_t app_uvc_control_dev_by_index(int index, bool if_open, int resolution_index);

esp_err_t app_uvc_get_dev_frame_info(int index, uvc_dev_info_t **dev_info);

void app_uvc_free_dev_frame_info(uvc_dev_info_t *dev_info);

esp_err_t app_uvc_get_connect_dev_num(int *num);

typedef struct {
    uint64_t session_id;
    uint64_t sequence;
    int64_t received_us;
    bool jpeg_envelope_ok;
} lina_uvc_frame_metadata_t;

uvc_host_frame_t *app_uvc_get_frame_by_index(int index, lina_uvc_frame_metadata_t *metadata);

esp_err_t app_uvc_return_frame_by_index(int index, uvc_host_frame_t *frame);

/* These are diagnostic snapshots of active UVC streams. They contain no frame buffers. */
#define LINA_FRAME_DIAGNOSTIC_STREAMS 2

typedef enum {
    LINA_FRAME_WAITING,
    LINA_FRAME_JPEG_ENVELOPE_OK,
    LINA_FRAME_INVALID_JPEG,
    LINA_FRAME_QUEUE_FULL,
    LINA_FRAME_BUFFER_LOSS,
    LINA_FRAME_TRANSFER_ERROR,
    LINA_FRAME_STALE,
} lina_frame_diagnostic_status_t;

typedef struct {
    uint64_t session_id;
    uint64_t sequence;
    int64_t received_us;
    int64_t age_us;
    uint16_t usb_address;
    uint8_t uvc_stream_index;
    lina_frame_diagnostic_status_t status;
} lina_frame_diagnostic_t;

size_t app_uvc_get_frame_diagnostics(lina_frame_diagnostic_t snapshots[LINA_FRAME_DIAGNOSTIC_STREAMS]);

esp_err_t app_uvc_init(void);

#ifdef __cplusplus
}
#endif
