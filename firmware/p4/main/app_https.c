/*
 * SPDX-FileCopyrightText: 2024-2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "esp_log.h"
#include "esp_http_server.h"
#include "app_uvc.h"
#include "balloon_observer.h"
#include "esp_spiffs.h"
#include "esp_system.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define TAG "HTTP_SERVER"

#define IS_FILE_EXT(filename, ext) \
    (strcasecmp(&filename[strlen(filename) - sizeof(ext) + 1], ext) == 0)

#define STATIC_PATH "/spiffs"

typedef struct {
    char id[9];
    uvc_dev_info_t *info;
} camera_t;

typedef struct {
    camera_t *cameras;
    int camera_count;
} camera_system_t;

static camera_system_t camera_system = {0};
static httpd_handle_t s_server = NULL;

static void clear_camera_system(void)
{
    if (camera_system.cameras == NULL) {
        camera_system.camera_count = 0;
        return;
    }

    // Release dynamically allocated per-camera resolution lists before rebuilding the snapshot.
    for (int i = 0; i < camera_system.camera_count; ++i) {
        app_uvc_free_dev_frame_info(camera_system.cameras[i].info);
    }
    free(camera_system.cameras);
    camera_system.cameras = NULL;
    camera_system.camera_count = 0;
}

static void update_camera_system(void)
{
    int connected_num = 0;
    app_uvc_get_connect_dev_num(&connected_num);

    clear_camera_system();
    if (connected_num <= 0) {
        return;
    }

    camera_system.cameras = calloc(connected_num, sizeof(camera_t));
    if (camera_system.cameras == NULL) {
        ESP_LOGE(TAG, "Failed to allocate memory for camera system");
        return;
    }

    camera_system.camera_count = connected_num;
    for (int i = 0; i < connected_num; ++i) {
        if (app_uvc_get_dev_frame_info(i, &camera_system.cameras[i].info) == ESP_OK) {
            snprintf(camera_system.cameras[i].id, sizeof(camera_system.cameras[i].id), "%d", camera_system.cameras[i].info->index);
        } else {
            ESP_LOGE(TAG, "Failed to get camera info for index %d", i);
        }
    }
}

/* Set HTTP response content type according to file extension */
static esp_err_t set_content_type_from_file(httpd_req_t *req, const char *filename)
{
    if (IS_FILE_EXT(filename, ".pdf")) {
        return httpd_resp_set_type(req, "application/pdf");
    } else if (IS_FILE_EXT(filename, ".html")) {
        return httpd_resp_set_type(req, "text/html");
    } else if (IS_FILE_EXT(filename, ".jpeg")) {
        return httpd_resp_set_type(req, "image/jpeg");
    } else if (IS_FILE_EXT(filename, ".ico")) {
        return httpd_resp_set_type(req, "image/x-icon");
    } else if (IS_FILE_EXT(filename, ".css")) {
        return httpd_resp_set_type(req, "text/css");
    } else if (IS_FILE_EXT(filename, ".js")) {
        return httpd_resp_set_type(req, "text/javascript");
    }
    /* This is a limited set only */
    /* For any other type always set as plain text */
    return httpd_resp_set_type(req, "text/plain");
}

static esp_err_t static_file_handler(httpd_req_t *req)
{
    const char *uri = req->uri;
    if (strstr(uri, LINA_PROFILE_PRIVATE_PREFIX)) {
        return httpd_resp_send_404(req);
    }
    char filepath[1024];
    char filepath_gz[1024];
    int ret;

    if (strcmp(uri, "/") == 0) {
        ret = snprintf(filepath, sizeof(filepath), "%s/index.html", STATIC_PATH);
        if (ret < 0 || ret >= sizeof(filepath)) {
            ESP_LOGE(TAG, "Static file path truncated for URI: %s", uri);
            httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "File path too long");
            return ESP_FAIL;
        }
        ret = snprintf(filepath_gz, sizeof(filepath_gz), "%s/index.html.gz", STATIC_PATH);
        if (ret < 0 || ret >= sizeof(filepath_gz)) {
            ESP_LOGE(TAG, "Static gzip file path truncated for URI: %s", uri);
            httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "File path too long");
            return ESP_FAIL;
        }
    } else {
        ret = snprintf(filepath, sizeof(filepath), "%s%s", STATIC_PATH, uri);
        if (ret < 0 || ret >= sizeof(filepath)) {
            ESP_LOGE(TAG, "Static file path truncated for URI: %s", uri);
            httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "File path too long");
            return ESP_FAIL;
        }
        ret = snprintf(filepath_gz, sizeof(filepath_gz), "%s%s.gz", STATIC_PATH, uri);
        if (ret < 0 || ret >= sizeof(filepath_gz)) {
            ESP_LOGE(TAG, "Static gzip file path truncated for URI: %s", uri);
            httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "File path too long");
            return ESP_FAIL;
        }
    }

    FILE *file = fopen(filepath, "rb");
    FILE *file_gz = fopen(filepath_gz, "rb");

    if (!file_gz && !file) {
        ESP_LOGE(TAG, "Static file not found: %s", filepath);
        httpd_resp_send_404(req);
        return ESP_FAIL;
    }

    if (file_gz) {
        // Prefer pre-compressed assets from SPIFFS when available.
        httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
        if (file) {
            fclose(file);
        }
        file = file_gz;
    }

    set_content_type_from_file(req, filepath);

    char buffer[1024];
    size_t read_bytes;
    while ((read_bytes = fread(buffer, 1, sizeof(buffer), file)) > 0) {
        ret = httpd_resp_send_chunk(req, buffer, read_bytes);
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "Failed to send static file chunk: %s", filepath);
            fclose(file);
            return ESP_FAIL;
        }
    }
    fclose(file);
    ret = httpd_resp_send_chunk(req, NULL, 0);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to finish static file response: %s", filepath);
    }
    return ret;
}

// API: GET /api/404
static esp_err_t get_404_handler(httpd_req_t *req)
{
    httpd_resp_send_404(req);
    return ESP_OK;
}

// API: GET /api/cameras
static esp_err_t get_cameras_handler(httpd_req_t *req)
{
    update_camera_system();
    size_t resolution_count = 0;
    for (int i = 0; i < camera_system.camera_count; ++i) {
        if (camera_system.cameras[i].info != NULL) {
            resolution_count += camera_system.cameras[i].info->resolution_count;
        }
    }

    size_t response_size = 128 + camera_system.camera_count * 128 + resolution_count * 80;
    char *response = (char *)calloc(1, response_size);
    if (response == NULL) {
        ESP_LOGE(TAG, "Failed to allocate camera response");
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "No memory");
        return ESP_ERR_NO_MEM;
    }

    int len = snprintf(response, response_size, "{\"limit\":%d,\"cameras\":[", camera_system.camera_count);

    for (int i = 0; i < camera_system.camera_count; ++i) {
        camera_t *cam = &camera_system.cameras[i];
        uvc_dev_info_t *info = cam->info;
        if (info == NULL) {
            len += snprintf(response + len, response_size - len, "{\"id\":\"%s\",\"resolutions\":[]}%s", cam->id,
                            (i < camera_system.camera_count - 1) ? "," : "");
            continue;
        }

        len += snprintf(response + len, response_size - len, "{\"id\":\"%s\",\"resolutions\":[", cam->id);
        for (int j = 0; j < info->resolution_count; ++j) {
            len += snprintf(response + len, response_size - len,
                            "{\"width\":%d,\"height\":%d,\"index\":%d}%s",
                            info->resolution[j].width, info->resolution[j].height, j,
                            (j < info->resolution_count - 1) ? "," : "");
        }
        len += snprintf(response + len, response_size - len, "]}%s",
                        (i < camera_system.camera_count - 1) ? "," : "");
    }
    len += snprintf(response + len, response_size - len, "],\"activated\":[");

    bool first_activated = true;
    for (int i = 0; i < camera_system.camera_count; ++i) {
        camera_t *cam = &camera_system.cameras[i];
        uvc_dev_info_t *info = cam->info;
        if (info != NULL && info->if_streaming && info->active_resolution >= 0 && info->active_resolution < info->resolution_count) {
            if (!first_activated) {
                len += snprintf(response + len, response_size - len, ",");
            }

            len += snprintf(response + len, response_size - len,
                            "{\"id\":\"%s\",\"resolution\":{\"width\":%d,\"height\":%d, \"index\":%d}}",
                            cam->id,
                            info->resolution[info->active_resolution].width,
                            info->resolution[info->active_resolution].height,
                            info->active_resolution);
            first_activated = false;
        }
    }
    len += snprintf(response + len, response_size - len, "]}");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_send(req, response, strlen(response));
    free(response);
    return ESP_OK;
}

// API: POST /api/active
static esp_err_t post_active_handler(httpd_req_t *req)
{
    char content[128];
    int received = 0;
    int remaining = req->content_len;

    if (remaining <= 0 || remaining >= sizeof(content)) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid request body");
        return ESP_FAIL;
    }

    while (remaining > 0) {
        int ret = httpd_req_recv(req, content + received, remaining);
        if (ret <= 0) {
            if (ret == HTTPD_SOCK_ERR_TIMEOUT) {
                continue;
            }
            httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Failed to read request body");
            return ESP_FAIL;
        }
        received += ret;
        remaining -= ret;
    }
    content[received] = '\0';

    if (received <= 0) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Failed to read request body");
        return ESP_FAIL;
    }

    int id = 0, resolution_index = 0;
    sscanf(content, "{\"id\":\"%d\",\"resolution\":{\"width\":%*d,\"height\":%*d,\"index\":%d}}", &id, &resolution_index);

    // Open streaming
    printf("id: %d, resolution_index %d\n", id, resolution_index);
    esp_err_t err = app_uvc_control_dev_by_index(id, true, resolution_index);
    if (err == ESP_ERR_INVALID_ARG) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid camera resolution");
        return ESP_FAIL;
    }
    if (err != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Failed to start stream");
        return ESP_FAIL;
    }
    // Wait for camera to start streaming
    vTaskDelay(200 / portTICK_PERIOD_MS);

    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_send(req, "{\"code\":200}", HTTPD_RESP_USE_STRLEN);
    return ESP_OK;
}

// API: POST /api/deactivate
static esp_err_t post_deactivate_handler(httpd_req_t *req)
{
    char content[64];
    int received = 0;
    int remaining = req->content_len;

    if (remaining <= 0 || remaining >= sizeof(content)) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid request body");
        return ESP_FAIL;
    }

    while (remaining > 0) {
        int ret = httpd_req_recv(req, content + received, remaining);
        if (ret <= 0) {
            if (ret == HTTPD_SOCK_ERR_TIMEOUT) {
                continue;
            }
            httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Failed to read request body");
            return ESP_FAIL;
        }
        received += ret;
        remaining -= ret;
    }
    content[received] = '\0';

    int id = 0;
    if (sscanf(content, "{\"id\":\"%d\"}", &id) != 1 && sscanf(content, "{\"id\":%d}", &id) != 1) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid camera id");
        return ESP_FAIL;
    }

    esp_err_t err = app_uvc_control_dev_by_index(id, false, -1);
    if (err != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "Camera not found");
        return ESP_FAIL;
    }

    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_send(req, "{\"code\":200}", HTTPD_RESP_USE_STRLEN);
    return ESP_OK;
}

#define PART_BOUNDARY "123456789000000000000987654321"
static const char *_STREAM_CONTENT_TYPE = "multipart/x-mixed-replace; boundary=" PART_BOUNDARY;
static const char *_STREAM_BOUNDARY = "--" PART_BOUNDARY "\r\n";
static const char *_STREAM_BOUNDARY_CONT = "\r\n--" PART_BOUNDARY "\r\n";
static const char *_STREAM_PART =
    "Content-Type: image/jpeg\r\nContent-Length: %zu\r\nX-Stream-Index: %d\r\n"
    "X-Lina-Frame-Session: %" PRIu64 "\r\nX-Lina-Frame-Sequence: %" PRIu64 "\r\n"
    "X-Lina-Frame-Received-Us: %" PRId64 "\r\nX-Lina-Frame-Age-Us: %" PRId64 "\r\n"
    "X-Lina-Jpeg-Envelope: %s\r\n\r\n";

static esp_err_t transfer_stream_frame(httpd_req_t *req, const uvc_host_frame_t *frame,
                                       const lina_uvc_frame_metadata_t *metadata, int stream_id,
                                       bool first_frame)
{
    const int64_t now_us = esp_timer_get_time();
    const bool identified = metadata->session_id != 0 && metadata->sequence != 0;
    const int64_t received_us = identified ? metadata->received_us : -1;
    const int64_t age_us = received_us >= 0 && now_us >= received_us ? now_us - received_us : -1;
    const char *envelope = "unavailable";
    if (identified) {
        envelope = metadata->jpeg_envelope_ok ? "ok" : "invalid";
    }

    char part_buf[384];
    int hlen = snprintf(part_buf, sizeof(part_buf), _STREAM_PART, frame->data_len, stream_id,
                        metadata->session_id, metadata->sequence, received_us, age_us, envelope);
    if (hlen < 0 || (size_t)hlen >= sizeof(part_buf)) {
        ESP_LOGE(TAG, "MJPEG part header format error");
        return ESP_FAIL;
    }

    const char *boundary = first_frame ? _STREAM_BOUNDARY : _STREAM_BOUNDARY_CONT;
    esp_err_t res = httpd_resp_send_chunk(req, boundary, strlen(boundary));
    if (res == ESP_OK) {
        res = httpd_resp_send_chunk(req, part_buf, (size_t)hlen);
    }
    if (res == ESP_OK) {
        res = httpd_resp_send_chunk(req, (const char *)frame->data, frame->data_len);
    }
    return res;
}

// API: GET /api/stream/*
static esp_err_t stream_worker(httpd_req_t *req, app_uvc_stream_client_t *client, int stream_id)
{
    esp_err_t res = ESP_OK;
    ESP_LOGI(TAG, "Start stream worker, stream ID: %d", stream_id);

    httpd_resp_set_type(req, _STREAM_CONTENT_TYPE);
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store, no-cache, must-revalidate, max-age=0");
    httpd_resp_set_hdr(req, "Pragma", "no-cache");
    httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
    httpd_resp_set_hdr(req, "Connection", "close");

    int frame_null_cnt = 0;
    int frame_cnt = 0;
    bool first_sent_frame = true;

    while (true) {
        uvc_host_frame_t *frame;
        lina_uvc_frame_metadata_t metadata;
        esp_err_t received = app_uvc_stream_next(client, &frame, &metadata);
        if (received == ESP_ERR_TIMEOUT) {
            if (++frame_null_cnt > 30) {
                res = received;
                break;
            }
            continue;
        }
        if (received != ESP_OK) {
            res = received;
            break;
        }

        frame_null_cnt = 0;
        // Discard the first 5 frames while the camera warms up.
        if (frame_cnt < 5) {
            ++frame_cnt;
        } else {
            res = transfer_stream_frame(req, frame, &metadata, stream_id, first_sent_frame);
            first_sent_frame = false;
        }

        esp_err_t returned = app_uvc_stream_return(client, frame);
        if (res == ESP_OK) {
            res = returned;
        }
        if (res != ESP_OK) {
            break;
        }
    }

    const esp_err_t finished = httpd_resp_send_chunk(req, NULL, 0);
    return res == ESP_OK ? finished : res;
}

typedef struct {
    httpd_req_t *req;
    app_uvc_stream_client_t *client;
    int stream_id;
} stream_req_ctx_t;

static void stream_task(void *arg)
{
    stream_req_ctx_t *ctx = (stream_req_ctx_t *)arg;
    if (ctx == NULL || ctx->req == NULL) {
        vTaskDelete(NULL);
        return;
    }

    const esp_err_t result = stream_worker(ctx->req, ctx->client, ctx->stream_id);
    if (result != ESP_OK && result != ESP_ERR_NOT_FOUND) {
        ESP_LOGW(TAG, "Camera #%d stream ended: %s", ctx->stream_id, esp_err_to_name(result));
    }
    if (httpd_req_async_handler_complete(ctx->req) != ESP_OK) {
        ESP_LOGE(TAG, "Failed to complete async stream request");
    }
    app_uvc_stream_release(ctx->client, true);
    free(ctx);
    vTaskDelete(NULL);
}

static esp_err_t get_stream_handler(httpd_req_t *req)
{
    const char *uri = req->uri;
    ESP_LOGI(TAG, "Received request for URI: %s", uri);

    const char *last_slash = strrchr(uri, '/');
    if (last_slash == NULL || *(last_slash + 1) == '\0') {
        ESP_LOGE(TAG, "Invalid URI format");
        httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "Invalid stream ID");
        return ESP_FAIL;
    }

    char *end;
    long requested = strtol(last_slash + 1, &end, 10);
    if (end == last_slash + 1 || (*end != '\0' && *end != '?') || requested < 0 || requested > UINT8_MAX) {
        httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "Invalid stream ID");
        return ESP_FAIL;
    }

    const int stream_id = (int)requested;
    app_uvc_stream_client_t *client = app_uvc_stream_acquire(stream_id);
    if (client == NULL) {
        httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "Camera not found");
        return ESP_FAIL;
    }
    httpd_req_t *async_req = NULL;
    esp_err_t err = httpd_req_async_handler_begin(req, &async_req);
    if (err != ESP_OK || async_req == NULL) {
        app_uvc_stream_release(client, false);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Server busy");
        return ESP_OK;
    }

    stream_req_ctx_t *ctx = calloc(1, sizeof(stream_req_ctx_t));
    if (ctx == NULL) {
        app_uvc_stream_release(client, false);
        httpd_req_async_handler_complete(async_req);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "No memory");
        return ESP_OK;
    }
    ctx->req = async_req;
    ctx->client = client;
    ctx->stream_id = stream_id;

    if (xTaskCreate(stream_task, "stream_task", 4096, ctx, 5, NULL) != pdPASS) {
        app_uvc_stream_release(client, false);
        free(ctx);
        httpd_req_async_handler_complete(async_req);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Failed to start stream worker");
        return ESP_OK;
    }

    return ESP_OK;
}

/* LINA Phase 1: diagnosis only, NO LINA outputs/valves. */
static esp_err_t lina_system_handler(httpd_req_t *req)
{
    int cam_count = 0;
    app_uvc_get_connect_dev_num(&cam_count);
    unsigned int heap_free = (unsigned int)esp_get_free_heap_size();
    unsigned int psram_free = (unsigned int)heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    long long up_ms = (long long)(esp_timer_get_time() / 1000);
    char response[320];
    int length = snprintf(response, sizeof(response),
        "{\"fw\":\"LINA-P4-V01-INTEGRATION-RC1\",\"camera_count\":%d,"
        "\"heap_free\":%u,\"psram_free\":%u,\"uptime_ms\":%lld}",
        cam_count, heap_free, psram_free, up_ms);
    if (length < 0 || length >= (int)sizeof(response)) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Status format error");
    }
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, response, length);
}

static esp_err_t frame_status_handler(httpd_req_t *req)
{
    lina_uvc_diagnostic_t streams[LINA_DIAGNOSTIC_STREAMS];
    const size_t count = app_uvc_diagnostics(streams);
    char response[1024] = "{\"streams\":[";
    size_t used = strlen(response);
    for (size_t i = 0; i < count; ++i) {
        const lina_uvc_diagnostic_t *d = &streams[i];
        const int length = snprintf(response + used, sizeof(response) - used,
            "%s{\"camera\":%d,\"session\":%" PRIu64 ",\"sequence\":%" PRIu64
            ",\"received_us\":%" PRId64 ",\"age_us\":%" PRId64 ",\"status\":\"%s\""
            ",\"fps_milli\":%" PRIu64 ",\"invalid_jpeg\":%u,\"queue_drops\":%u"
            ",\"usb_errors\":%u,\"buffer_losses\":%u}",
            i ? "," : "", d->camera, d->frame.session_id, d->frame.sequence,
            d->frame.received_us, d->age_us, d->state, d->fps_milli, d->invalid_jpeg,
            d->queue_drops, d->usb_errors, d->buffer_losses);
        if (length < 0 || (size_t)length >= sizeof(response) - used - 2) {
            return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Frame status format error");
        }
        used += (size_t)length;
    }
    memcpy(response + used, "]}", 2);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, response, used + 2);
}

static bool read_balloon_parameter(const char *query, const char *key, int *number, bool optional)
{
    char value[12];
    const esp_err_t result = httpd_query_key_value(query, key, value, sizeof(value));
    if (result == ESP_ERR_NOT_FOUND && optional) {
        *number = 0;
        return true;
    }
    if (result != ESP_OK) return false;
    char *end;
    long parsed = strtol(value, &end, 10);
    if (end == value || *end != '\0' || parsed < 0 || parsed > UINT8_MAX) {
        return false;
    }
    *number = (int)parsed;
    return true;
}

static esp_err_t post_balloon_reference(httpd_req_t *req)
{
    char query[112];
    int camera, x, y, bed_left, bed_right;
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK ||
        !read_balloon_parameter(query, "camera", &camera, false) ||
        !read_balloon_parameter(query, "x", &x, false) ||
        !read_balloon_parameter(query, "y", &y, false) ||
        !read_balloon_parameter(query, "bed_left", &bed_left, true) ||
        !read_balloon_parameter(query, "bed_right", &bed_right, true)) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid balloon reference parameters");
    }
    const uint64_t session = app_uvc_vga_session(camera);
    if (session == 0) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Activate a 640x480 MJPEG stream first");
    }
    esp_err_t err = balloon_observer_reference(camera, session, x, y, bed_left, bed_right);
    if (err != ESP_OK) {
        return httpd_resp_send_err(req, err == ESP_ERR_INVALID_ARG ? HTTPD_400_BAD_REQUEST :
                                   HTTPD_500_INTERNAL_SERVER_ERROR, "Balloon reference not available");
    }
    if (app_uvc_vga_session(camera) != session) {
        balloon_observer_gap(camera, session, true);
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Camera stream changed");
    }
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"state\":\"reference_pending\"}");
}

static esp_err_t get_balloon_status(httpd_req_t *req)
{
    const balloon_observer_status_t status = balloon_observer_status();
    char response[512];
    int length = snprintf(response, sizeof(response),
        "{\"state\":\"%s\",\"camera\":%d,\"session\":%" PRIu64 ",\"sequence\":%" PRIu64
        ",\"age_us\":%" PRId64 ",\"decode_us\":%" PRId64 ",\"detection_us\":%" PRId64
        ",\"processing_us\":%" PRId64 ",\"decode_errors\":%u,\"busy_skips\":%u"
        ",\"present\":%s,\"area\":%u,\"bbox\":[%d,%d,%d,%d]"
        ",\"anchored_present\":%s,\"nozzle_state\":\"%s\",\"nozzle_x\":%d,\"nozzle_y\":%d"
        ",\"reference_saved\":%s,\"fill_diameter_grid\":%u,\"fill_threshold_grid\":%u}",
        status.state, status.camera, status.session, status.sequence, status.age_us,
        status.decode_us, status.detection_us, status.processing_us, status.decode_errors,
        status.busy_skips, status.present ? "true" : "false", status.area,
        status.x, status.y, status.width, status.height,
        status.anchored_present ? "true" : "false", status.nozzle_state, status.nozzle_x, status.nozzle_y,
        status.reference_saved ? "true" : "false", status.fill_diameter_grid, status.fill_threshold_grid);
    if (length < 0 || (size_t)length >= sizeof(response)) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Balloon status format error");
    }
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, response, length);
}

static esp_err_t start_webserver(void)
{
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.stack_size = 1024 * 6;
    config.task_priority = 10;
    config.lru_purge_enable = true;
    config.max_open_sockets = 7;
    config.max_uri_handlers = 10;
    /* Use the URI wildcard matching function in order to
     * allow the same handler to respond to multiple different
     * target URIs which match the wildcard scheme */
    config.uri_match_fn = httpd_uri_match_wildcard;

    httpd_uri_t system_get = {
        .uri = "/api/system",
        .method = HTTP_GET,
        .handler = lina_system_handler,
        .user_ctx = NULL
    };
    httpd_uri_t cameras_get = {
        .uri = "/api/cameras",
        .method = HTTP_GET,
        .handler = get_cameras_handler,
        .user_ctx = NULL
    };

    httpd_uri_t active_post = {
        .uri = "/api/active",
        .method = HTTP_POST,
        .handler = post_active_handler,
        .user_ctx = NULL
    };

    httpd_uri_t deactivate_post = {
        .uri = "/api/deactivate",
        .method = HTTP_POST,
        .handler = post_deactivate_handler,
        .user_ctx = NULL
    };

    const httpd_uri_t frame_status_get = {
        .uri = "/api/frame-status", .method = HTTP_GET, .handler = frame_status_handler,
    };
    const httpd_uri_t reference_post = {
        .uri = "/api/balloon/reference", .method = HTTP_POST, .handler = post_balloon_reference,
    };
    const httpd_uri_t balloon_get = {
        .uri = "/api/balloon", .method = HTTP_GET, .handler = get_balloon_status,
    };

    httpd_uri_t static_handler = {
        .uri = "*",
        .method = HTTP_GET,
        .handler = static_file_handler,
        .user_ctx = NULL
    };

    httpd_uri_t stream_get = {
        .uri = "/api/stream/*",
        .method = HTTP_GET,
        .handler = get_stream_handler,
        .user_ctx = NULL
    };

    httpd_uri_t api_404_get = {
        .uri = "/api/404",
        .method = HTTP_GET,
        .handler = get_404_handler,
        .user_ctx = NULL
    };

    config.core_id = tskNO_AFFINITY;
    if (httpd_start(&s_server, &config) == ESP_OK) {
        httpd_register_uri_handler(s_server, &active_post);
        httpd_register_uri_handler(s_server, &deactivate_post);
        httpd_register_uri_handler(s_server, &cameras_get);
        httpd_register_uri_handler(s_server, &api_404_get);
        httpd_register_uri_handler(s_server, &stream_get);
        httpd_register_uri_handler(s_server, &system_get);
        if (httpd_register_uri_handler(s_server, &frame_status_get) != ESP_OK ||
            httpd_register_uri_handler(s_server, &reference_post) != ESP_OK ||
            httpd_register_uri_handler(s_server, &balloon_get) != ESP_OK) {
            ESP_LOGE(TAG, "Could not register balloon observation endpoints");
        }
        httpd_register_uri_handler(s_server, &static_handler);
    } else {
        goto exit;
    }

    return ESP_OK;
exit:
    return ESP_FAIL;
}

void app_https_init(void)
{
    esp_vfs_spiffs_conf_t conf = {
        .base_path = STATIC_PATH,
        .partition_label = "storage",
        .max_files = 5,   // This decides the maximum number of files that can be created on the storage
        .format_if_mount_failed = false
    };

    const esp_err_t mounted = esp_vfs_spiffs_register(&conf);
    if (mounted != ESP_OK) {
        ESP_LOGE(TAG, "Cannot mount optical reference and browser storage: %s", esp_err_to_name(mounted));
        return;
    }
    balloon_observer_boot(app_uvc_set_autonomous);
    const esp_err_t http = start_webserver();
    if (http != ESP_OK) {
        ESP_LOGW(TAG, "Browser interface unavailable: %s", esp_err_to_name(http));
    }
}
