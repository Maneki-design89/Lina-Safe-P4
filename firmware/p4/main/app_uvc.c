/*
 * SPDX-FileCopyrightText: 2024-2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdio.h>
#include <string.h>
#include <sys/queue.h>
#include "esp_err.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "freertos/queue.h"
#include "usb/uvc_host.h"
#include "app_uvc.h"
#include "balloon_observer.h"
#include "lina_mjpeg_frame.h"

#define DEFAULT_FRAME_BUFFERS 2 // Number of frames from the camera when SPIRAM is unavailable
#define JPG_MIN_SIZE 40000
#define JPG_COMPRESSION_RATIO 6
#define max(a, b) ((a) > (b) ? (a) : (b))
#define UVC_ESTIMATE_JPG_SIZE_B(width, height, bpp) \
    (max(((width) * (height) * (bpp) / 8) / JPG_COMPRESSION_RATIO, JPG_MIN_SIZE))
#define UVC_DESC_DWFRAMEINTERVAL_TO_FPS(dwFrameInterval) (((dwFrameInterval) != 0) ? 10000000 / ((float)(dwFrameInterval)) : 0)

static const char *TAG = "uvc";

static const char *FORMAT_STR[] = {
    "FORMAT_UNDEFINED",
    "FORMAT_MJPEG",
    "FORMAT_YUY2",
    "FORMAT_H264",
    "FORMAT_H265",
    "FORMAT_NV12",
};

static const char *uvc_format_to_str(int format)
{
    // Keep log formatting safe when a camera reports an unknown or unsupported format.
    if (format >= 0 && format < sizeof(FORMAT_STR) / sizeof(FORMAT_STR[0])) {
        return FORMAT_STR[format];
    }

    ESP_LOGE(TAG, "Unknown UVC format: %d", format);
    return "FORMAT_UNKNOWN";
}

#define EVENT_DISCONNECT ((1 << 2))
#define EVENT_START      ((1 << 3))
#define EVENT_STOP       ((1 << 4))
#define EVENT_IDLE       ((1 << 5))
#define EVENT_AUTONOMOUS ((1 << 6))

#define HTTP_FRAME_QUEUE_DEPTH 2

#define EVENT_ALL          (EVENT_DISCONNECT | EVENT_START | EVENT_STOP | EVENT_IDLE | EVENT_AUTONOMOUS)
typedef struct {
    uvc_host_frame_t *frame;
    lina_uvc_frame_metadata_t metadata;
} queued_frame_t;

typedef struct uvc_dev_s {
    uint8_t index;
    uint16_t dev_addr;
    uint8_t uvc_stream_index;
    uint16_t vid;
    uint16_t pid;
    uvc_host_stream_hdl_t stream;
    EventGroupHandle_t event_group;
    QueueHandle_t frame_queue;
    bool if_streaming;
    bool disconnected;
    bool idle_stopping;
    bool autonomous;
    uint64_t capture_session;
    lina_uvc_diagnostic_t diagnostic;
    int64_t first_frame_us;
    unsigned clients;
    unsigned frame_users;
    int active_frame_index;                        // Only used for if_streaming is true
    int require_frame_index;
    int64_t last_frame_time_us;
    int64_t lina_last_diag_us;
    size_t frame_info_num;
    SLIST_ENTRY(uvc_dev_s) list_entry;
    uvc_host_frame_info_t frame_info[];
} uvc_dev_t;

typedef struct {
    int uvc_dev_num;
    SLIST_HEAD(list_dev, uvc_dev_s) uvc_devices_list;
} uvc_dev_obj_t;

static uvc_dev_obj_t p_uvc_dev_obj = {0};
static SemaphoreHandle_t devices_lock;
static uint64_t last_capture_session;
static bool autonomous_requested;

/* Caller holds devices_lock. Retired devices keep their ID until their users leave. */
static uvc_dev_t *find_device(int index)
{
    uvc_dev_t *dev;
    SLIST_FOREACH(dev, &p_uvc_dev_obj.uvc_devices_list, list_entry) {
        if (dev->index == index) {
            return dev;
        }
    }
    return NULL;
}

static int vga_mjpeg_index(const uvc_dev_t *dev)
{
    for (size_t i = 0; i < dev->frame_info_num; ++i) {
        const uvc_host_frame_info_t *mode = &dev->frame_info[i];
        if (mode->format == UVC_VS_FORMAT_MJPEG && mode->h_res == 640 && mode->v_res == 480) return (int)i;
    }
    return -1;
}

/* The existing runtime camera index can be reused by another USB device.
 * Start only when there is one unambiguous VGA MJPEG source. */
static void update_autonomous_locked(void)
{
    uvc_dev_t *selected = NULL;
    int vga = -1;
    uvc_dev_t *dev;
    if (autonomous_requested) {
        SLIST_FOREACH(dev, &p_uvc_dev_obj.uvc_devices_list, list_entry) {
            if (dev->disconnected) continue;
            const int index = vga_mjpeg_index(dev);
            if (index < 0) continue;
            if (selected != NULL) {
                selected = NULL;
                break;
            }
            selected = dev;
            vga = index;
        }
    }

    SLIST_FOREACH(dev, &p_uvc_dev_obj.uvc_devices_list, list_entry) {
        const bool autonomous = dev == selected;
        if (autonomous == dev->autonomous) continue;
        dev->autonomous = autonomous;
        if (autonomous) {
            dev->require_frame_index = vga;
            xEventGroupSetBits(dev->event_group, EVENT_AUTONOMOUS);
        } else {
            balloon_observer_gap(dev->index, dev->capture_session, true);
            if (!dev->disconnected && dev->clients == 0) {
                xEventGroupSetBits(dev->event_group, EVENT_IDLE);
            }
        }
    }
}

void app_uvc_set_autonomous(bool enabled)
{
    xSemaphoreTake(devices_lock, portMAX_DELAY);
    autonomous_requested = enabled;
    update_autonomous_locked();
    xSemaphoreGive(devices_lock);
}

static float camera_fps(const uvc_host_frame_info_t *mode)
{
    if (mode->format == UVC_VS_FORMAT_MJPEG && mode->h_res == 640 && mode->v_res == 480) {
        /* 100 ns interval units; cameras round 1/15 s in either direction. */
        const uint32_t interval_15_fps = 666666;
        if (mode->interval_type == 0) {
            const uint32_t min = mode->interval_min;
            const uint32_t max = mode->interval_max;
            const uint32_t step = mode->interval_step;
            for (uint32_t interval = interval_15_fps; interval <= interval_15_fps + 1; ++interval) {
                if (interval >= min && interval <= max &&
                    (step == 0 ? interval == min : (interval - min) % step == 0)) {
                    return UVC_DESC_DWFRAMEINTERVAL_TO_FPS(interval);
                }
            }
        } else {
            for (unsigned i = 0; i < mode->interval_type && i < CONFIG_UVC_INTERVAL_ARRAY_SIZE; ++i) {
                if (mode->interval[i] == interval_15_fps || mode->interval[i] == interval_15_fps + 1) {
                    return UVC_DESC_DWFRAMEINTERVAL_TO_FPS(mode->interval[i]);
                }
            }
        }
    }
    return UVC_DESC_DWFRAMEINTERVAL_TO_FPS(mode->default_interval);
}

static esp_err_t uvc_open(uvc_dev_t *dev, int frame_index);
static esp_err_t uvc_cleanup_stream(uvc_dev_t *dev);

static size_t uvc_get_urb_size(size_t frame_size)
{
    const size_t small_frame_size = 80 * 1024;
    const size_t medium_frame_size = 160 * 1024;
    const size_t small_urb_size = 4 * 1024;
    const size_t medium_urb_size = 8 * 1024;
    const size_t large_urb_size = 10 * 1024;

    size_t urb_size = large_urb_size;
    // Use smaller URBs for small frames to save memory, and larger URBs for big frames to reduce interrupt pressure.
    if (frame_size <= small_frame_size) {
        urb_size = small_urb_size;
    } else if (frame_size <= medium_frame_size) {
        urb_size = medium_urb_size;
    }

    return urb_size;
}

static int uvc_get_frame_buffer_count(size_t frame_size)
{
#if CONFIG_SPIRAM
    if (frame_size == 0) {
        ESP_LOGE(TAG, "Invalid frame size for SPIRAM frame buffer calculation");
        return 0;
    }

    // Frame buffers require contiguous allocations, so the largest free block is the practical limit.
    size_t free_spiram = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    size_t largest_spiram = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
    size_t buffer_count = largest_spiram / frame_size;
    buffer_count = buffer_count > 8 ? 8 : buffer_count; // Limit the maximum number of frame buffers to prevent excessive memory usage

    if (buffer_count == 0) {
        ESP_LOGE(TAG, "Not enough SPIRAM for one frame buffer, free=%zu, largest=%zu, frame_size=%zu", free_spiram, largest_spiram, frame_size);
        return 0;
    }

    ESP_LOGI(TAG, "SPIRAM frame buffers: free=%zu, largest=%zu, frame_size=%zu, count=%zu", free_spiram, largest_spiram, frame_size, buffer_count);
    return (int)buffer_count;
#else
    (void)frame_size;
    return DEFAULT_FRAME_BUFFERS;
#endif
}

static esp_err_t uvc_cleanup_stream(uvc_dev_t *dev)
{
    xSemaphoreTake(devices_lock, portMAX_DELAY);
    const bool was_streaming = dev->if_streaming;
    dev->if_streaming = false;
    const uint64_t session = dev->capture_session;
    dev->capture_session = 0;
    xSemaphoreGive(devices_lock);
    if (session != 0) {
        balloon_observer_gap(dev->index, session, true);
    }
    if (dev->stream == NULL) {
        return ESP_OK;
    }

    esp_err_t final_err = ESP_OK;
    if (was_streaming) {
        esp_err_t err = uvc_host_stream_stop(dev->stream);
        if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
            ESP_LOGW(TAG, "Cam[%d] stream_stop failed: %s", dev->index, esp_err_to_name(err));
            final_err = err;
        }
    }

    queued_frame_t queued;
    while (xQueueReceive(dev->frame_queue, &queued, 0) == pdTRUE) {
        esp_err_t err = uvc_host_frame_return(dev->stream, queued.frame);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "Cam[%d] frame_return failed: %s", dev->index, esp_err_to_name(err));
        }
    }

    esp_err_t close_err = ESP_FAIL;
    for (int i = 0; i < 3; i++) {
        xSemaphoreTake(devices_lock, portMAX_DELAY);
        const bool frames_in_use = dev->frame_users != 0;
        xSemaphoreGive(devices_lock);
        close_err = frames_in_use ? ESP_ERR_INVALID_STATE : uvc_host_stream_close(dev->stream);
        if (close_err == ESP_OK) {
            break;
        }
        ESP_LOGW(TAG, "Cam[%d] stream_close retry %d failed: %s", dev->index, i + 1, esp_err_to_name(close_err));
        vTaskDelay(pdMS_TO_TICKS(20));
    }

    if (close_err != ESP_OK) {
        ESP_LOGE(TAG, "Cam[%d] stream_close failed permanently: %s", dev->index, esp_err_to_name(close_err));
        return close_err;
    }

    dev->stream = NULL;
    return final_err;
}

static void usb_lib_task(void *arg)
{
    // Install USB Host driver. Should only be called once in entire application
    const usb_host_config_t host_config = {
        .skip_phy_setup = false,
        .intr_flags = ESP_INTR_FLAG_LEVEL1,
    };
    ESP_ERROR_CHECK(usb_host_install(&host_config));
    xTaskNotifyGive(arg);

    bool has_clients = true;
    bool has_devices = false;
    while (has_clients) {
        uint32_t event_flags;
        ESP_ERROR_CHECK(usb_host_lib_handle_events(portMAX_DELAY, &event_flags));
        if (event_flags & USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS) {
            ESP_LOGI(TAG, "Get FLAGS_NO_CLIENTS");
            if (ESP_OK == usb_host_device_free_all()) {
                ESP_LOGI(TAG, "All devices marked as free, no need to wait FLAGS_ALL_FREE event");
                has_clients = false;
            } else {
                ESP_LOGI(TAG, "Wait for the FLAGS_ALL_FREE");
                has_devices = true;
            }
        }
        if (has_devices && event_flags & USB_HOST_LIB_EVENT_FLAGS_ALL_FREE) {
            ESP_LOGI(TAG, "Get FLAGS_ALL_FREE");
            has_clients = false;
        }
    }
    ESP_LOGI(TAG, "No more clients and devices, uninstall USB Host library");

    // Clean up USB Host
    vTaskDelay(100 / portTICK_PERIOD_MS); // Short delay to allow clients clean-up
    usb_host_uninstall();
    ESP_LOGD(TAG, "USB Host library is uninstalled");
    vTaskDelete(NULL);
}

static void uvc_task(void *arg)
{
    uvc_dev_t *dev = (uvc_dev_t *)arg;
    dev->event_group = xEventGroupCreate();
    dev->frame_queue = xQueueCreate(HTTP_FRAME_QUEUE_DEPTH, sizeof(queued_frame_t));
    if (dev->event_group == NULL || dev->frame_queue == NULL) {
        ESP_LOGE(TAG, "Cannot allocate camera event group or frame queue");
        goto delete_device;
    }

    xSemaphoreTake(devices_lock, portMAX_DELAY);
    int index = 0;
    while (index <= UINT8_MAX && find_device(index) != NULL) {
        ++index;
    }
    if (index > UINT8_MAX) {
        xSemaphoreGive(devices_lock);
        goto delete_device;
    }
    dev->index = index;
    SLIST_INSERT_HEAD(&p_uvc_dev_obj.uvc_devices_list, dev, list_entry);
    p_uvc_dev_obj.uvc_dev_num++;
    update_autonomous_locked();
    xSemaphoreGive(devices_lock);

    bool start_pending = false;
    while (true) {
        xSemaphoreTake(devices_lock, portMAX_DELAY);
        const bool retry = !dev->if_streaming && (dev->stream != NULL || dev->autonomous);
        xSemaphoreGive(devices_lock);
        TickType_t wait = retry ? pdMS_TO_TICKS(1000) : portMAX_DELAY;
        EventBits_t uxBits = xEventGroupWaitBits(dev->event_group, EVENT_ALL, pdTRUE, pdFALSE, wait);
        if (uxBits & EVENT_DISCONNECT) {
            break;
        }

        xSemaphoreTake(devices_lock, portMAX_DELAY);
        const bool autonomous = dev->autonomous;
        const bool stop = (uxBits & EVENT_STOP) && !autonomous;
        const bool idle = (uxBits & EVENT_IDLE) && dev->clients == 0 && !autonomous;
        const bool retry_start = uxBits == 0 && autonomous && !dev->if_streaming;
        if (idle && !(uxBits & EVENT_STOP) && dev->stream != NULL) {
            dev->idle_stopping = true;
        }
        const int frame_index = dev->require_frame_index;
        xSemaphoreGive(devices_lock);

        if (stop || idle) {
            start_pending = false;
        }
        if ((uxBits & EVENT_START) || ((uxBits & EVENT_AUTONOMOUS) && autonomous) || retry_start) {
            start_pending = true;
        }
        if (stop || idle || uxBits == 0) {
            esp_err_t err = uvc_cleanup_stream(dev);
            if (err != ESP_OK) {
                ESP_LOGW(TAG, "Cam[%d] cleanup needs retry: %s", dev->index, esp_err_to_name(err));
            }
        }

        if (start_pending) {
            if (dev->if_streaming && dev->active_frame_index == frame_index) {
                start_pending = false;
                continue;
            }
            if (dev->if_streaming || dev->stream != NULL) {
                ESP_LOGW(TAG, "Cam[%d] start requested while stream exists, resetting stream first", dev->index);
                esp_err_t err = uvc_cleanup_stream(dev);
                if (err != ESP_OK) {
                    ESP_LOGE(TAG, "Cam[%d] cleanup before start failed: %s", dev->index, esp_err_to_name(err));
                    if (dev->stream != NULL) {
                        continue;
                    }
                }
                vTaskDelay(pdMS_TO_TICKS(20));
            }

            start_pending = false;
            if (frame_index < 0 || (size_t)frame_index >= dev->frame_info_num) {
                ESP_LOGE(TAG, "Cam[%d] invalid frame index: %d", dev->index, frame_index);
                continue;
            }

            ESP_LOGI(TAG, "Open the uvc device");
            esp_err_t err = ESP_FAIL;
            for (int i = 0; i < 3; i++) {
                err = uvc_open(dev, frame_index);
                if (err == ESP_OK) {
                    break;
                }
                ESP_LOGW(TAG, "Cam[%d] open retry %d failed: %s", dev->index, i + 1, esp_err_to_name(err));
                (void)uvc_cleanup_stream(dev);
                vTaskDelay(pdMS_TO_TICKS(30));
            }
            if (err != ESP_OK) {
                ESP_LOGE(TAG, "Cam[%d] open failed: %s", dev->index, esp_err_to_name(err));
                continue;
            }

            uvc_host_stream_format_t vs_format = {
                .h_res = dev->frame_info[frame_index].h_res,
                .v_res = dev->frame_info[frame_index].v_res,
                .fps = camera_fps(&dev->frame_info[frame_index]),
                .format = dev->frame_info[frame_index].format
            };
            err = uvc_host_stream_format_select(dev->stream, &vs_format);
            if (err != ESP_OK) {
                ESP_LOGE(TAG, "Cam[%d] format_select failed: %s", dev->index, esp_err_to_name(err));
                (void)uvc_cleanup_stream(dev);
                continue;
            }

            ESP_LOGI(TAG, "uvc begin to stream");
            err = uvc_host_stream_start(dev->stream);
            if (err != ESP_OK) {
                ESP_LOGE(TAG, "Cam[%d] stream_start failed: %s", dev->index, esp_err_to_name(err));
                (void)uvc_cleanup_stream(dev);
                continue;
            }
            uvc_host_stream_format_t negotiated;
            if (uvc_host_stream_format_get(dev->stream, &negotiated) == ESP_OK) {
                ESP_LOGI(TAG, "Cam[%d] negotiated %u x %u at %.2f fps", dev->index,
                         negotiated.h_res, negotiated.v_res, negotiated.fps);
            }

            xSemaphoreTake(devices_lock, portMAX_DELAY);
            dev->last_frame_time_us = 0;
            dev->active_frame_index = frame_index;
            dev->idle_stopping = false;
            dev->if_streaming = !dev->disconnected;
            if (dev->if_streaming) {
                dev->capture_session = ++last_capture_session;
                dev->diagnostic = (lina_uvc_diagnostic_t){
                    .frame = {.session_id = dev->capture_session, .received_us = -1},
                    .camera = dev->index,
                    .state = "waiting",
                };
            }
            xSemaphoreGive(devices_lock);
        }
    }

    // The driver context and queue must outlive both close and every HTTP client.
    while (dev->stream != NULL) {
        (void)uvc_cleanup_stream(dev);
        if (dev->stream != NULL) {
            vTaskDelay(pdMS_TO_TICKS(1000));
        }
    }
    while (true) {
        xSemaphoreTake(devices_lock, portMAX_DELAY);
        if (dev->clients == 0 && dev->frame_users == 0) {
            SLIST_REMOVE(&p_uvc_dev_obj.uvc_devices_list, dev, uvc_dev_s, list_entry);
            xSemaphoreGive(devices_lock);
            break;
        }
        xSemaphoreGive(devices_lock);
        vTaskDelay(pdMS_TO_TICKS(50));
    }

delete_device:
    if (dev->frame_queue != NULL) {
        vQueueDelete(dev->frame_queue);
    }
    if (dev->event_group != NULL) {
        vEventGroupDelete(dev->event_group);
    }
    free(dev);
    vTaskDelete(NULL);
}

void driver_event_cb(const uvc_host_driver_event_data_t *event, void *user_ctx)
{
    uvc_dev_t *dev = NULL;

    switch (event->type) {
    case UVC_HOST_DRIVER_EVENT_DEVICE_CONNECTED: {
        ESP_LOGI(TAG, "Device connected");

        dev = (uvc_dev_t *)calloc(1, sizeof(uvc_dev_t) + (event->device_connected.frame_info_num) * sizeof(uvc_host_frame_info_t));
        assert(dev != NULL);

        dev->dev_addr = event->device_connected.dev_addr;
        dev->uvc_stream_index = event->device_connected.uvc_stream_index;
        dev->frame_info_num = event->device_connected.frame_info_num;
        ESP_LOGI(TAG, "USB address %u, UVC stream %u", dev->dev_addr, dev->uvc_stream_index);

        uvc_host_frame_info_t *frame_info = (uvc_host_frame_info_t *)calloc(dev->frame_info_num, sizeof(uvc_host_frame_info_t));
        assert(frame_info);

        esp_err_t err = uvc_host_get_frame_list(dev->dev_addr, dev->uvc_stream_index, (uvc_host_frame_info_t (*)[])frame_info, &dev->frame_info_num);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "USB device %u get frame list failed: %s", dev->dev_addr, esp_err_to_name(err));
            free(frame_info);
            free(dev);
            dev = NULL;
            return;
        }
        int pick_frame_info_num = 0;
        for (int i = 0; i < dev->frame_info_num; i++) {
            const char *format_str = uvc_format_to_str(frame_info[i].format);
            if (frame_info[i].format == UVC_VS_FORMAT_MJPEG) {
                dev->frame_info[pick_frame_info_num] = frame_info[i];
                pick_frame_info_num++;
                ESP_LOGI(TAG, "Pick USB device %u %s %u*%u@%.1ffps", dev->dev_addr, format_str, frame_info[i].h_res, frame_info[i].v_res,
                         UVC_DESC_DWFRAMEINTERVAL_TO_FPS(frame_info[i].default_interval));
            } else {
                ESP_LOGI(TAG, "Drop USB device %u %s %u*%u@%.1ffps", dev->dev_addr, format_str, frame_info[i].h_res, frame_info[i].v_res,
                         UVC_DESC_DWFRAMEINTERVAL_TO_FPS(frame_info[i].default_interval));
            }
        }
        dev->frame_info_num = pick_frame_info_num;

        free(frame_info);
        if (pick_frame_info_num == 0) {
            ESP_LOGE(TAG, "Not supported FORMAT_MJPEG, ignore USB device %u", dev->dev_addr);
            free(dev);
            dev = NULL;
            return;
        }
        break;
    }
    default:
        break;
    }

    if (dev != NULL && xTaskCreate(uvc_task, "uvc_task", 4096, dev, 5, NULL) != pdPASS) {
        ESP_LOGE(TAG, "Cannot create camera task");
        free(dev);
    }
}

void stream_callback(const uvc_host_stream_event_data_t *event, void *user_ctx)
{
    uvc_dev_t *dev = (uvc_dev_t *)user_ctx;
    switch (event->type) {
    case UVC_HOST_TRANSFER_ERROR:
        xSemaphoreTake(devices_lock, portMAX_DELAY);
        ++dev->diagnostic.usb_errors;
        dev->diagnostic.state = "transfer_error";
        balloon_observer_gap(dev->index, dev->capture_session, false);
        xSemaphoreGive(devices_lock);
        ESP_LOGE(TAG, "Cam[%d] USB error", dev->index);
        break;
    case UVC_HOST_DEVICE_DISCONNECTED:
        ESP_LOGW(TAG, "Cam[%d] disconnected", dev->index);
        xSemaphoreTake(devices_lock, portMAX_DELAY);
        if (!dev->disconnected) {
            dev->disconnected = true;
            balloon_observer_gap(dev->index, dev->capture_session, true);
            --p_uvc_dev_obj.uvc_dev_num;
            update_autonomous_locked();
            xEventGroupSetBits(dev->event_group, EVENT_DISCONNECT);
        }
        xSemaphoreGive(devices_lock);
        break;
    case UVC_HOST_FRAME_BUFFER_OVERFLOW:
        xSemaphoreTake(devices_lock, portMAX_DELAY);
        ++dev->diagnostic.buffer_losses;
        dev->diagnostic.state = "buffer_loss";
        balloon_observer_gap(dev->index, dev->capture_session, false);
        xSemaphoreGive(devices_lock);
        ESP_LOGW(TAG, "Cam[%d] Frame buffer overflow", dev->index);
        break;
    case UVC_HOST_FRAME_BUFFER_UNDERFLOW:
        xSemaphoreTake(devices_lock, portMAX_DELAY);
        ++dev->diagnostic.buffer_losses;
        dev->diagnostic.state = "buffer_loss";
        balloon_observer_gap(dev->index, dev->capture_session, false);
        xSemaphoreGive(devices_lock);
        ESP_LOGD(TAG, "Cam[%d] Frame buffer underflow", dev->index);
        break;
    default:
        abort();
        break;
    }
}

bool frame_callback(const uvc_host_frame_t *frame, void *user_ctx)
{
    uvc_dev_t *dev = (uvc_dev_t *)user_ctx;
    xSemaphoreTake(devices_lock, portMAX_DELAY);
    if (!dev->if_streaming || dev->disconnected) {
        xSemaphoreGive(devices_lock);
        return true;
    }
    int64_t now_us = esp_timer_get_time();
    float fps = 0.0f;
    float interval_ms = 0.0f;

    // Track instant FPS in the device object so each camera owns its timing state.
    if (dev->last_frame_time_us > 0) {
        interval_ms = (now_us - dev->last_frame_time_us) / 1000.0f;
        if (interval_ms > 0.0f) {
            fps = 1000.0f / interval_ms;
        }
    }
    dev->last_frame_time_us = now_us;

    switch (frame->vs_format.format) {
    case UVC_VS_FORMAT_YUY2:
    case UVC_VS_FORMAT_H264:
    case UVC_VS_FORMAT_H265:
    case UVC_VS_FORMAT_MJPEG:
        /* LINA_P4_V02R1: throttle per-frame serial output; still log USB capture FPS. */
            {
                if (now_us - dev->lina_last_diag_us >= 1000000LL) {
                    ESP_LOGI(TAG, "Cam[%d] Frame received, size: %d, fps=%.2f", dev->index, frame->data_len, fps);
                    dev->lina_last_diag_us = now_us;
                }
            }
        break;
    default:
        ESP_LOGI(TAG, "Unsupported format!");
        break;
    }
    lina_uvc_diagnostic_t *diagnostic = &dev->diagnostic;
    const bool mjpeg = frame->vs_format.format == UVC_VS_FORMAT_MJPEG;
    const bool readable = frame->data && frame->data_len > 0 && frame->data_len <= frame->data_buffer_len;
    const bool envelope_ok = mjpeg && lina_mjpeg_envelope_ok(frame->data, frame->data_len,
        frame->data_buffer_len, frame->vs_format.h_res, frame->vs_format.v_res);
    diagnostic->frame.received_us = now_us;
    diagnostic->frame.jpeg_envelope_ok = envelope_ok;
    if (++diagnostic->frame.sequence == 1) {
        dev->first_frame_us = now_us;
    } else if (now_us > dev->first_frame_us) {
        diagnostic->fps_milli = (diagnostic->frame.sequence - 1) * UINT64_C(1000000000) /
                                (now_us - dev->first_frame_us);
    }
    if (mjpeg && !envelope_ok) {
        ++diagnostic->invalid_jpeg;
    }
    diagnostic->state = !mjpeg ? "unsupported_format" : envelope_ok ? "jpeg_envelope_ok" : "invalid_jpeg";
    if (mjpeg && frame->vs_format.h_res == 640 && frame->vs_format.v_res == 480) {
        if (envelope_ok) {
            balloon_observer_frame(dev->index, dev->capture_session, diagnostic->frame.sequence,
                                   frame->data, frame->data_len, now_us, dev->autonomous);
        } else {
            balloon_observer_gap(dev->index, dev->capture_session, false);
        }
    }
    const queued_frame_t queued = {.frame = (uvc_host_frame_t *)frame, .metadata = diagnostic->frame};
    const bool for_http = readable && dev->clients != 0;
    const bool queue_full = for_http && xQueueSend(dev->frame_queue, &queued, 0) != pdPASS;
    if (queue_full) {
        ++diagnostic->queue_drops;
        diagnostic->state = "queue_full";
    }
    const bool drop = !for_http || queue_full;
    xSemaphoreGive(devices_lock);
    // false transfers ownership to the HTTP consumer or the cleanup path.
    return drop;
}

static esp_err_t uvc_open(uvc_dev_t *dev, int frame_index)
{
    size_t frame_size = UVC_ESTIMATE_JPG_SIZE_B(dev->frame_info[frame_index].h_res, dev->frame_info[frame_index].v_res, 16);
    int number_of_frame_buffers = uvc_get_frame_buffer_count(frame_size);
    size_t urb_size = uvc_get_urb_size(frame_size);
    if (number_of_frame_buffers <= 0) {
        ESP_LOGE(TAG, "Failed to calculate frame buffers for UVC[%d], frame_size=%zu", dev->index, frame_size);
        return ESP_ERR_NO_MEM;
    }

    const uvc_host_stream_config_t stream_config = {
        .event_cb = stream_callback,
        .frame_cb = frame_callback,
        .user_ctx = dev,
        .usb = {
            .dev_addr = dev->dev_addr,
            .vid = 0,
            .pid = 0,
            .uvc_stream_index = dev->uvc_stream_index,
        },
        .vs_format = {
            .h_res = dev->frame_info[frame_index].h_res,
            .v_res = dev->frame_info[frame_index].v_res,
            .fps = camera_fps(&dev->frame_info[frame_index]),
            .format = dev->frame_info[frame_index].format,
        },
        .advanced = {
            .number_of_frame_buffers = number_of_frame_buffers,
            .frame_size = frame_size,
#if CONFIG_SPIRAM
            .frame_heap_caps = MALLOC_CAP_SPIRAM,
#else
            .frame_heap_caps = 0,
#endif
            .number_of_urbs = 3,
            .urb_size = urb_size,
        },
    };

    ESP_LOGI(TAG, "Open UVC[%d] with requested %u x %u at %.2f fps", dev->index,
             stream_config.vs_format.h_res, stream_config.vs_format.v_res, stream_config.vs_format.fps);
    ESP_LOGI(TAG, "UVC[%d] buffers: frame_size=%zu, frame_buffers=%d, urb_size=%zu", dev->index, frame_size, number_of_frame_buffers, urb_size);
    esp_err_t err = uvc_host_stream_open(&stream_config, pdMS_TO_TICKS(5000), &dev->stream);
    if (ESP_OK != err) {
        ESP_LOGI(TAG, "Failed to open UVC[%d]", dev->index);
        return ESP_FAIL;
    }
#if CONFIG_PRINTF_CAMERA_USB_DESC
    uvc_host_desc_print(dev->stream);
#endif

    return ESP_OK;
}

esp_err_t app_uvc_init(void)
{
    devices_lock = xSemaphoreCreateMutex();
    ESP_ERROR_CHECK(devices_lock != NULL ? ESP_OK : ESP_ERR_NO_MEM);
    BaseType_t task_created = xTaskCreate(usb_lib_task, "usb_lib", 4096, xTaskGetCurrentTaskHandle(), 15, NULL);
    assert(task_created == pdPASS);
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

    // UVC driver install
    const uvc_host_driver_config_t default_driver_config = {
        .driver_task_stack_size = 5 * 1024,
        .driver_task_priority = configMAX_PRIORITIES - 1,
        .xCoreID = 1,
        .create_background_task = true,
        .event_cb = driver_event_cb,
    };
    ESP_ERROR_CHECK(uvc_host_install(&default_driver_config));
    return ESP_OK;
}

esp_err_t app_uvc_control_dev_by_index(int index, bool if_open, int resolution_index)
{
    xSemaphoreTake(devices_lock, portMAX_DELAY);
    uvc_dev_t *dev = find_device(index);
    esp_err_t result = ESP_OK;
    if (dev == NULL || dev->disconnected) {
        result = ESP_ERR_NOT_FOUND;
    } else if (if_open && (resolution_index < 0 || (size_t)resolution_index >= dev->frame_info_num)) {
        result = ESP_ERR_INVALID_ARG;
    } else if (if_open && dev->autonomous && resolution_index != dev->require_frame_index) {
        result = ESP_ERR_INVALID_STATE;
    } else if (if_open) {
        dev->require_frame_index = resolution_index;
        xEventGroupSetBits(dev->event_group, EVENT_START);
    } else if (dev->clients == 0 && !dev->autonomous) {
        // A viewer closes its HTTP stream separately. Deactivation must not stop other viewers.
        dev->idle_stopping = false;
        xEventGroupSetBits(dev->event_group, EVENT_STOP);
    }
    xSemaphoreGive(devices_lock);
    return result;
}

esp_err_t app_uvc_get_dev_frame_info(int index, uvc_dev_info_t **dev_info)
{
    ESP_RETURN_ON_FALSE(dev_info != NULL, ESP_ERR_INVALID_ARG, TAG, "Invalid pointer");
    *dev_info = NULL;

    xSemaphoreTake(devices_lock, portMAX_DELAY);
    uvc_dev_t *dev;
    SLIST_FOREACH(dev, &p_uvc_dev_obj.uvc_devices_list, list_entry) {
        if (!dev->disconnected && index-- == 0) {
            break;
        }
    }
    if (dev == NULL) {
        xSemaphoreGive(devices_lock);
        return ESP_ERR_NOT_FOUND;
    }
    size_t info_size = sizeof(uvc_dev_info_t) + dev->frame_info_num * sizeof(uvc_resolution_t);
    uvc_dev_info_t *info = calloc(1, info_size);
    if (info == NULL) {
        xSemaphoreGive(devices_lock);
        return ESP_ERR_NO_MEM;
    }

    info->index  = dev->index;
    info->if_streaming = dev->if_streaming;
    info->resolution_count = dev->frame_info_num;
    info->active_resolution = dev->active_frame_index;

    for (int i = 0; i < dev->frame_info_num; i++) {
        info->resolution[i].width = dev->frame_info[i].h_res;
        info->resolution[i].height = dev->frame_info[i].v_res;
    }

    *dev_info = info;
    xSemaphoreGive(devices_lock);
    return ESP_OK;
}

void app_uvc_free_dev_frame_info(uvc_dev_info_t *dev_info)
{
    free(dev_info);
}

esp_err_t app_uvc_get_connect_dev_num(int *num)
{
    ESP_RETURN_ON_FALSE(num != NULL, ESP_ERR_INVALID_ARG, TAG, "Invalid pointer");
    xSemaphoreTake(devices_lock, portMAX_DELAY);
    *num = p_uvc_dev_obj.uvc_dev_num;
    xSemaphoreGive(devices_lock);
    return ESP_OK;
}

app_uvc_stream_client_t *app_uvc_stream_acquire(int index)
{
    xSemaphoreTake(devices_lock, portMAX_DELAY);
    uvc_dev_t *dev = find_device(index);
    if (dev != NULL && !dev->disconnected) {
        ++dev->clients;
        if (dev->idle_stopping) {
            xEventGroupSetBits(dev->event_group, EVENT_START);
        }
    } else {
        dev = NULL;
    }
    xSemaphoreGive(devices_lock);
    return dev;
}

void app_uvc_stream_release(app_uvc_stream_client_t *client, bool stop_when_idle)
{
    queued_frame_t unused[HTTP_FRAME_QUEUE_DEPTH];
    unsigned count = 0;
    xSemaphoreTake(devices_lock, portMAX_DELAY);
    if (--client->clients == 0) {
        // Release HTTP-owned buffers while retaining the capture for the P4.
        while (client->autonomous && count < HTTP_FRAME_QUEUE_DEPTH &&
               xQueueReceive(client->frame_queue, &unused[count], 0) == pdTRUE) {
            ++count;
        }
        client->frame_users += count;
        if (stop_when_idle && !client->disconnected && !client->autonomous) {
            xEventGroupSetBits(client->event_group, EVENT_IDLE);
        }
    }
    xSemaphoreGive(devices_lock);
    for (unsigned i = 0; i < count; ++i) {
        (void)app_uvc_stream_return(client, unused[i].frame);
    }
}

esp_err_t app_uvc_stream_next(app_uvc_stream_client_t *client, uvc_host_frame_t **frame,
                              lina_uvc_frame_metadata_t *metadata)
{
    *frame = NULL;
    xSemaphoreTake(devices_lock, portMAX_DELAY);
    if (client->disconnected) {
        xSemaphoreGive(devices_lock);
        return ESP_ERR_NOT_FOUND;
    }
    if (!client->if_streaming) {
        xSemaphoreGive(devices_lock);
        vTaskDelay(pdMS_TO_TICKS(1000));
        return ESP_ERR_TIMEOUT;
    }

    ++client->frame_users;
    xSemaphoreGive(devices_lock);
    queued_frame_t queued;
    const bool received = xQueueReceive(client->frame_queue, &queued, pdMS_TO_TICKS(1000)) == pdTRUE;
    xSemaphoreTake(devices_lock, portMAX_DELAY);
    const bool disconnected = client->disconnected;
    const bool available = received && client->if_streaming && !disconnected &&
                           queued.metadata.session_id == client->capture_session;
    if (!received) {
        --client->frame_users;
    }
    xSemaphoreGive(devices_lock);

    if (received) {
        if (available) {
            *frame = queued.frame;
            *metadata = queued.metadata;
            return ESP_OK;
        }
        (void)app_uvc_stream_return(client, queued.frame);
    }
    return disconnected ? ESP_ERR_NOT_FOUND : ESP_ERR_TIMEOUT;
}

esp_err_t app_uvc_stream_return(app_uvc_stream_client_t *client, uvc_host_frame_t *frame)
{
    // frame_users keeps the negotiated stream alive until the driver sees the return.
    esp_err_t err = uvc_host_frame_return(client->stream, frame);
    xSemaphoreTake(devices_lock, portMAX_DELAY);
    --client->frame_users;
    xSemaphoreGive(devices_lock);
    return err;
}

uint64_t app_uvc_vga_session(int index)
{
    uint64_t session = 0;
    xSemaphoreTake(devices_lock, portMAX_DELAY);
    uvc_dev_t *dev = find_device(index);
    if (dev && dev->if_streaming && !dev->disconnected) {
        const uvc_host_frame_info_t *mode = &dev->frame_info[dev->active_frame_index];
        if (mode->h_res == 640 && mode->v_res == 480 && mode->format == UVC_VS_FORMAT_MJPEG) {
            session = dev->capture_session;
        }
    }
    xSemaphoreGive(devices_lock);
    return session;
}

size_t app_uvc_diagnostics(lina_uvc_diagnostic_t out[LINA_DIAGNOSTIC_STREAMS])
{
    size_t count = 0;
    xSemaphoreTake(devices_lock, portMAX_DELAY);
    const int64_t now = esp_timer_get_time();
    uvc_dev_t *dev;
    SLIST_FOREACH(dev, &p_uvc_dev_obj.uvc_devices_list, list_entry) {
        if (!dev->if_streaming || dev->disconnected) {
            continue;
        }
        lina_uvc_diagnostic_t *snapshot = &out[count++];
        *snapshot = dev->diagnostic;
        snapshot->age_us = snapshot->frame.received_us < 0 ? -1 : now - snapshot->frame.received_us;
        if (snapshot->age_us >= 0 && !lina_frame_timestamp_fresh(snapshot->frame.received_us, now)) {
            snapshot->state = "stale";
        }
        if (count == LINA_DIAGNOSTIC_STREAMS) {
            break;
        }
    }
    xSemaphoreGive(devices_lock);
    return count;
}
