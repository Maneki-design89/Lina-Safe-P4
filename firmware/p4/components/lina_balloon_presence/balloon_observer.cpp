#include "balloon_observer.h"
#include "balloon_presence.hpp"
#include "balloon_profile.hpp"
#include "esp_log.h"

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
constexpr int64_t reference_timeout_us = 2000000;

struct Job {
    uint64_t revision, session;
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
    bool reference_needed = true, auto_resume = false, reference_saved = false;
    bool pending = false;
    bool busy = false;
    int camera = -1;
    uint64_t session = 0;
    uint64_t revision = 0;
    uint64_t sequence = 0, result_sequence = 0;
    int64_t last_us = -1, reference_deadline_us = 0;
    int64_t decode_us = -1, detection_us = -1, processing_us = -1;
    unsigned decode_errors = 0, busy_skips = 0;
    const char *state = "uncalibrated";
    lina::BalloonCalibration geometry{};
    Job job{};
    lina::BalloonObservation result{};
};

std::atomic<Observer *> observer{nullptr};
void (*set_autonomous_mode)(bool) = nullptr;
constexpr const char *tag = "balloon";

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
    case lina::BalloonState::view_changed: return "view_changed";
    case lina::BalloonState::no_candidate: return "no_candidate";
    case lina::BalloonState::ambiguous: return "ambiguous";
    case lina::BalloonState::candidate: return "candidate";
    case lina::BalloonState::present: return "present";
    }
    return "invalid_frame";
}

// Caller holds the observer lock. Pending work cannot publish after expiry.
void expire_reference(Observer &work, int64_t now_us)
{
    if (work.armed && work.reference_needed && now_us >= work.reference_deadline_us) {
        ++work.revision;
        work.pending = false;
        work.armed = false;
        work.last_us = -1;
        work.result = {};
        work.state = "reference_timeout";
    }
}

void analyze(void *argument)
{
    auto &work = *static_cast<Observer *>(argument);
    uint64_t detector_revision = 0, detector_session = 0;
    while (true) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        xSemaphoreTake(work.lock, portMAX_DELAY);
        expire_reference(work, esp_timer_get_time());
        if (!work.pending) {
            xSemaphoreGive(work.lock);
            continue;
        }
        Job job = work.job;
        work.pending = false;
        work.busy = true;
        xSemaphoreGive(work.lock);

        if (detector_session != job.session) {
            work.detector->reset_sequence();
            detector_session = job.session;
        } else if (detector_revision != job.revision) {
            work.detector->invalidate();
        }
        detector_revision = job.revision;
        const int64_t decode_start = esp_timer_get_time();
        const bool decoded = decode(work, job.length);
        const int64_t decoded_at = esp_timer_get_time();
        const lina::BalloonFrame frame{work.decoded, decoded_size, stride, width, height};
        lina::BalloonObservation result{};
        bool reference_ready = false;
        const bool analyzed = decoded && decoded_at - job.received_us <= freshness_us;
        if (!analyzed) {
            work.detector->invalidate();
            result.state = lina::BalloonState::invalid_frame;
        } else if (job.reference) {
            reference_ready = work.detector->calibrate(frame, job.geometry);
        } else {
            result = work.detector->observe(frame, job.sequence, job.received_us);
        }

        const int64_t finished_at = esp_timer_get_time();
        bool save_reference = false;
        xSemaphoreTake(work.lock, portMAX_DELAY);
        expire_reference(work, esp_timer_get_time());
        if (work.revision == job.revision) {
            if (reference_ready) {
                work.reference_needed = false;
                work.auto_resume = job.geometry.bed_left == 0 && job.geometry.bed_right == 0;
                save_reference = work.auto_resume;
            }
            work.decode_errors += !decoded;
            work.decode_us = decoded_at - decode_start;
            work.detection_us = analyzed ? finished_at - decoded_at : -1;
            work.processing_us = finished_at - job.received_us;
            work.result = result;
            work.last_us = job.received_us;
            work.result_sequence = job.sequence;
            work.state = reference_ready ? "reference_ready" :
                         (job.reference && analyzed) ? "reference_unsuitable" : state_name(result.state);
        }
        work.busy = save_reference;
        xSemaphoreGive(work.lock);

        if (save_reference) {
            const bool saved = lina::save_balloon_profile(work.detector->reference_image(),
                                                          work.detector->learned_geometry());
            xSemaphoreTake(work.lock, portMAX_DELAY);
            const bool activate = work.auto_resume && !work.reference_needed;
            if (activate) work.reference_saved = saved;
            work.busy = false;
            xSemaphoreGive(work.lock);
            if (!saved) ESP_LOGW(tag, "Could not save optical reference");
            if (activate && set_autonomous_mode) set_autonomous_mode(true);
        }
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

extern "C" void balloon_observer_boot(void (*set_autonomous)(bool))
{
    set_autonomous_mode = set_autonomous;
    auto *image = static_cast<lina::ObservationGrid *>(
        heap_caps_malloc(sizeof(lina::ObservationGrid), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!image) {
        ESP_LOGW(tag, "No memory to restore optical reference");
        return;
    }
    new (image) lina::ObservationGrid;
    lina::BalloonCalibration geometry{};
    bool restored = false;
    if (lina::load_balloon_profile(*image, geometry)) {
        Observer *work = initialize();
        if (work && work->detector->restore_reference(*image, geometry)) {
            xSemaphoreTake(work->lock, portMAX_DELAY);
            work->reference_needed = false;
            work->auto_resume = work->reference_saved = true;
            work->state = "waiting_camera";
            xSemaphoreGive(work->lock);
            restored = true;
            ESP_LOGI(tag, "Restored optical reference");
        } else {
            ESP_LOGW(tag, "Could not restore optical reference");
        }
    }
    heap_caps_free(image);
    if (restored && set_autonomous_mode) set_autonomous_mode(true);
}

extern "C" esp_err_t balloon_observer_reference(int camera, uint64_t session, int x, int y, int bed_left, int bed_right)
{
    const lina::BalloonCalibration geometry{x, y, bed_left, bed_right};
    const bool automatic = bed_left == 0 && bed_right == 0;
    if (camera < 0 || session == 0 ||
        (automatic ? !lina::BalloonPresence::nozzle_in_grid(x, y) :
                     !lina::BalloonPresence::calibration_valid(geometry))) {
        return ESP_ERR_INVALID_ARG;
    }
    Observer *work = observer.load();
    if (!work) work = initialize();
    if (!work) return ESP_ERR_NO_MEM;

    if (!automatic && set_autonomous_mode) set_autonomous_mode(false);
    xSemaphoreTake(work->lock, portMAX_DELAY);
    ++work->revision;
    work->armed = true;
    work->reference_needed = true;
    work->auto_resume = false;
    work->reference_saved = false;
    work->reference_deadline_us = esp_timer_get_time() + reference_timeout_us;
    work->sequence = 0;
    work->decode_us = work->detection_us = work->processing_us = -1;
    work->decode_errors = work->busy_skips = 0;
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

extern "C" void balloon_observer_frame(int camera, uint64_t session, uint64_t sequence, const uint8_t *jpeg, size_t length, int64_t received_us, bool autonomous)
{
    Observer *work = observer.load();
    if (!work || xSemaphoreTake(work->lock, 0) != pdTRUE) return;
    expire_reference(*work, esp_timer_get_time());
    if (autonomous && work->auto_resume && !work->reference_needed &&
        (!work->armed || session != work->session)) {
        ++work->revision;
        work->armed = true;
        work->camera = camera;
        work->session = session;
        work->sequence = 0;
        work->last_us = -1;
        work->result = {};
        work->state = "waiting";
    }
    if (!work->armed || work->camera != camera || work->session != session || sequence <= work->sequence) {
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
        ++work->busy_skips;
        xSemaphoreGive(work->lock);
        return;
    }

    std::memcpy(work->jpeg, jpeg, length);
    work->sequence = sequence;
    work->job = {work->revision, session, sequence, received_us, length,
                 work->reference_needed, work->geometry};
    work->pending = true;
    xSemaphoreGive(work->lock);
    xTaskNotifyGive(work->task);
}

static const char *nozzle_state_name(lina::NozzleState state)
{
    switch (state) {
    case lina::NozzleState::unavailable: return "unavailable";
    case lina::NozzleState::missing: return "missing";
    case lina::NozzleState::ambiguous: return "ambiguous";
    case lina::NozzleState::searching: return "searching";
    case lina::NozzleState::found: return "found";
    }
    return "unavailable";
}

extern "C" balloon_observer_status_t balloon_observer_status(void)
{
    balloon_observer_status_t status{};
    status.state = "uncalibrated";
    status.nozzle_state = "unavailable";
    status.nozzle_x = status.nozzle_y = -1;
    status.camera = -1;
    status.age_us = status.decode_us = status.detection_us = status.processing_us = -1;
    Observer *work = observer.load();
    if (!work) return status;
    xSemaphoreTake(work->lock, portMAX_DELAY);
    expire_reference(*work, esp_timer_get_time());
    status.state = work->state;
    status.session = work->session;
    status.sequence = work->last_us < 0 ? 0 : work->result_sequence;
    status.decode_us = work->decode_us;
    status.detection_us = work->detection_us;
    status.processing_us = work->processing_us;
    status.decode_errors = work->decode_errors;
    status.busy_skips = work->busy_skips;
    status.camera = work->camera;
    status.reference_saved = work->reference_saved;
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
            status.anchored_present = status.present && work->result.near_detected_nozzle;
            const auto &nozzle = work->result.nozzle;
            status.nozzle_state = nozzle_state_name(nozzle.state);
            if (nozzle.state == lina::NozzleState::found) {
                status.nozzle_x = nozzle.x;
                status.nozzle_y = nozzle.y;
            }
        }
    }
    xSemaphoreGive(work->lock);
    return status;
}
