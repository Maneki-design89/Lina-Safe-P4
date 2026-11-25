#include "balloon_observer.h"
#include "balloon_presence.hpp"

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <new>

#include "driver/jpeg_decode.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

namespace {
constexpr size_t jpeg_limit = 128 * 1024;
constexpr unsigned width = 640;
constexpr unsigned height = 480;
constexpr size_t stride = width * 3;
constexpr size_t decoded_size = stride * height;
constexpr int64_t freshness_us = 500000;

struct Job {
    uint64_t revision;
    uint64_t sequence;
    int64_t received_us;
    size_t length;
    bool reference;
    lina::BalloonCalibration geometry;
};

struct Observer {
    SemaphoreHandle_t lock = nullptr;
    TaskHandle_t task = nullptr;
    jpeg_decoder_handle_t decoder = nullptr;
    uint8_t *jpeg = nullptr;
    uint8_t *decoded = nullptr;
    size_t decoded_capacity = 0;
    lina::BalloonPresence *detector = nullptr;
    bool armed = false;
    bool reference_needed = true;
    bool pending = false;
    bool busy = false;
    int camera = -1;
    uint64_t session = 0;
    uint64_t revision = 0;
    uint64_t sequence = 0;
    int64_t last_us = -1;
    const char *state = "uncalibrated";
    lina::BalloonCalibration geometry{};
    Job job{};
    lina::BalloonObservation result{};
};

std::atomic<Observer *> observer{nullptr};

bool decode(Observer &work, size_t length)
{
    jpeg_decode_picture_info_t info{};
    if (jpeg_decoder_get_info(work.jpeg, length, &info) != ESP_OK ||
        info.width != width || info.height != height) {
        return false;
    }
    jpeg_decode_cfg_t settings{};
    settings.output_format = JPEG_DECODE_OUT_FORMAT_RGB888;
    settings.rgb_order = JPEG_DEC_RGB_ELEMENT_ORDER_BGR;
    uint32_t written = 0;
    return jpeg_decoder_process(work.decoder, &settings, work.jpeg, length,
                                work.decoded, work.decoded_capacity, &written) == ESP_OK &&
           written == decoded_size;
}

const char *state_name(lina::BalloonState state)
{
    switch (state) {
    case lina::BalloonState::uncalibrated: return "uncalibrated";
    case lina::BalloonState::invalid_frame: return "invalid_frame";
    case lina::BalloonState::no_candidate: return "no_candidate";
    case lina::BalloonState::ambiguous: return "ambiguous";
    case lina::BalloonState::candidate: return "candidate";
    case lina::BalloonState::present: return "present";
    }
    return "invalid_frame";
}

void analyze(void *argument)
{
    auto &work = *static_cast<Observer *>(argument);
    uint64_t detector_revision = 0;
    while (true) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        xSemaphoreTake(work.lock, portMAX_DELAY);
        if (!work.pending) {
            xSemaphoreGive(work.lock);
            continue;
        }
        Job job = work.job;
        work.pending = false;
        work.busy = true;
        xSemaphoreGive(work.lock);

        if (detector_revision != job.revision) {
            work.detector->invalidate();
            detector_revision = job.revision;
        }
        const auto decoded = decode(work, job.length);
        const lina::BalloonFrame frame{work.decoded, decoded_size, stride, width, height};
        lina::BalloonObservation result{};
        bool reference_ready = false;
        if (!decoded || esp_timer_get_time() - job.received_us > freshness_us) {
            work.detector->invalidate();
            result.state = lina::BalloonState::invalid_frame;
        } else if (job.reference) {
            reference_ready = work.detector->calibrate(frame, job.geometry);
        } else {
            result = work.detector->observe(frame, job.sequence, job.received_us);
        }

        xSemaphoreTake(work.lock, portMAX_DELAY);
        if (work.revision == job.revision) {
            if (reference_ready) {
                work.reference_needed = false;
            }
            work.result = result;
            work.last_us = job.received_us;
            work.state = reference_ready ? "reference_ready" : state_name(result.state);
        }
        work.busy = false;
        xSemaphoreGive(work.lock);
    }
}

void release_failed_setup(Observer *work)
{
    if (work->decoder) jpeg_del_decoder_engine(work->decoder);
    if (work->lock) vSemaphoreDelete(work->lock);
    std::free(work->jpeg);
    std::free(work->decoded);
    // The detector has trivially destructible fixed-size buffers.
    if (work->detector) heap_caps_free(work->detector);
    delete work;
}

Observer *initialize()
{
    auto *work = new (std::nothrow) Observer;
    if (!work) return nullptr;
    work->lock = xSemaphoreCreateMutex();
    auto *storage = heap_caps_malloc(sizeof(lina::BalloonPresence), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (storage) {
        work->detector = new (storage) lina::BalloonPresence;
    }

    size_t jpeg_capacity = 0;
    jpeg_decode_memory_alloc_cfg_t input{};
    input.buffer_direction = JPEG_DEC_ALLOC_INPUT_BUFFER;
    work->jpeg = static_cast<uint8_t *>(jpeg_alloc_decoder_mem(jpeg_limit, &input, &jpeg_capacity));

    jpeg_decode_memory_alloc_cfg_t output{};
    output.buffer_direction = JPEG_DEC_ALLOC_OUTPUT_BUFFER;
    work->decoded = static_cast<uint8_t *>(jpeg_alloc_decoder_mem(decoded_size, &output, &work->decoded_capacity));

    jpeg_decode_engine_cfg_t engine{};
    engine.timeout_ms = 200;
    if (!work->lock || !work->detector || !work->jpeg || jpeg_capacity < jpeg_limit ||
        !work->decoded || work->decoded_capacity < decoded_size ||
        jpeg_new_decoder_engine(&engine, &work->decoder) != ESP_OK ||
        xTaskCreate(analyze, "balloon", 8192, work, 4, &work->task) != pdPASS) {
        release_failed_setup(work);
        return nullptr;
    }
    observer.store(work);
    return work;
}
}

extern "C" esp_err_t balloon_observer_reference(int camera, uint64_t session, int x, int y, int bed_left, int bed_right)
{
    const lina::BalloonCalibration geometry{x, y, bed_left, bed_right};
    if (camera < 0 || session == 0 || !lina::BalloonPresence::calibration_valid(geometry)) {
        return ESP_ERR_INVALID_ARG;
    }
    Observer *work = observer.load();
    if (!work) work = initialize();
    if (!work) return ESP_ERR_NO_MEM;

    xSemaphoreTake(work->lock, portMAX_DELAY);
    ++work->revision;
    work->armed = true;
    work->reference_needed = true;
    work->camera = camera;
    work->session = session;
    work->geometry = geometry;
    work->pending = false;
    work->last_us = -1;
    work->result = {};
    work->state = "reference_pending";
    xSemaphoreGive(work->lock);
    return ESP_OK;
}

extern "C" void balloon_observer_gap(int camera, uint64_t session, bool stream_ended)
{
    Observer *work = observer.load();
    if (!work) return;
    xSemaphoreTake(work->lock, portMAX_DELAY);
    if (work->armed && work->camera == camera && work->session == session) {
        ++work->revision;
        work->pending = false;
        work->armed = !stream_ended;
        work->last_us = -1;
        work->result = {};
        work->state = stream_ended ? "stream_ended" : "invalid_frame";
    }
    xSemaphoreGive(work->lock);
}

extern "C" void balloon_observer_frame(int camera, uint64_t session, const uint8_t *jpeg, size_t length, int64_t received_us)
{
    Observer *work = observer.load();
    if (!work || xSemaphoreTake(work->lock, 0) != pdTRUE) return;
    if (!work->armed || work->camera != camera || work->session != session) {
        xSemaphoreGive(work->lock);
        return;
    }
    if (!jpeg || length < 4 || length > jpeg_limit || jpeg[0] != 0xff || jpeg[1] != 0xd8 ||
        jpeg[length - 2] != 0xff || jpeg[length - 1] != 0xd9) {
        ++work->revision;
        work->pending = false;
        work->last_us = -1;
        work->result = {};
        work->state = "invalid_frame";
        xSemaphoreGive(work->lock);
        return;
    }
    // No second capture queue. An occupied slot causes deliberate decimation.
    if (work->busy || work->pending) {
        xSemaphoreGive(work->lock);
        return;
    }

    std::memcpy(work->jpeg, jpeg, length);
    work->job = {work->revision, ++work->sequence, received_us, length,
                 work->reference_needed, work->geometry};
    work->pending = true;
    xSemaphoreGive(work->lock);
    xTaskNotifyGive(work->task);
}

extern "C" balloon_observer_status_t balloon_observer_status(void)
{
    balloon_observer_status_t status{};
    status.state = "uncalibrated";
    status.camera = -1;
    status.age_us = -1;
    Observer *work = observer.load();
    if (!work) return status;
    xSemaphoreTake(work->lock, portMAX_DELAY);
    status.state = work->state;
    status.camera = work->camera;
    if (work->last_us >= 0) {
        status.age_us = esp_timer_get_time() - work->last_us;
        if (status.age_us > freshness_us) {
            status.state = "stale";
        } else {
            status.x = work->result.x;
            status.y = work->result.y;
            status.width = work->result.width;
            status.height = work->result.height;
            status.area = work->result.area;
            status.present = work->result.state == lina::BalloonState::present;
        }
    }
    xSemaphoreGive(work->lock);
    return status;
}
