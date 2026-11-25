#pragma once

#include "sdkconfig.h"

#if CONFIG_DISPLAY_FPS_DIAGNOSTICS || CONFIG_HOLOMATE_SPI_FLUSH_BLOCKING_WAIT
#include <esp_lcd_panel_io.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <esp_private/esp_clk.h>
#include <freertos/FreeRTOS.h>
#if CONFIG_HOLOMATE_SPI_FLUSH_BLOCKING_WAIT
#include <freertos/semphr.h>
#endif
#include <lvgl.h>
#include <algorithm>
#include <cstdint>

// One SPI display on this board. Only the completion callback runs in ISR context.
namespace DisplayFpsDiagnostics {
#if CONFIG_DISPLAY_FPS_DIAGNOSTICS
struct Samples {
    uint32_t frames = 0;
    uint32_t intervals = 0;
    uint64_t interval_us = 0;
    uint64_t max_interval_us = 0;
    uint64_t work_us = 0;
    uint64_t max_work_us = 0;
    int64_t last_us = 0;

    void Add(int64_t now, uint64_t work = 0) {
        ++frames;
        if (last_us != 0) {
            const uint64_t delta = now - last_us;
            ++intervals;
            interval_us += delta;
            max_interval_us = std::max(max_interval_us, delta);
        }
        last_us = now;
        work_us += work;
        max_work_us = std::max(max_work_us, work);
    }
};

struct DurationSamples {
    uint64_t total_us = 0;
    uint64_t max_us = 0;

    void Add(uint64_t us) {
        total_us += us;
        max_us = std::max(max_us, us);
    }
};

struct GifFrameTiming {
    int64_t start_us = 0;
    int64_t decoded_us = 0;
    int64_t canvas_start_us = 0;
    int64_t canvas_done_us = 0;
    int64_t submitted_us = 0;
    const void* source = nullptr;
    uint16_t width = 0;
    uint16_t height = 0;
    uint32_t delay_ms = 0;
    uint32_t due_late_ms = 0;
};

struct GifStageSamples {
    DurationSamples decode;
    DurationSamples canvas;
    DurationSamples submit;
    DurationSamples due_late;
    const void* source = nullptr;
    uint16_t width = 0;
    uint16_t height = 0;
    uint32_t delay_min_ms = UINT32_MAX;
    uint32_t delay_max_ms = 0;
    bool mixed_sources = false;

    void Add(const GifFrameTiming& frame, bool first) {
        if (!first && (source != frame.source || width != frame.width || height != frame.height)) {
            mixed_sources = true;
        }
        source = frame.source;
        width = frame.width;
        height = frame.height;
        decode.Add(frame.decoded_us - frame.start_us);
        canvas.Add(frame.canvas_done_us - frame.canvas_start_us);
        submit.Add(frame.submitted_us - frame.canvas_done_us);
        due_late.Add(static_cast<uint64_t>(frame.due_late_ms) * 1000);
        delay_min_ms = std::min(delay_min_ms, frame.delay_ms);
        delay_max_ms = std::max(delay_max_ms, frame.delay_ms);
    }
};

inline portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
inline Samples gif;
inline GifStageSamples gif_stages;
inline Samples refresh;
inline uint32_t strips = 0;
inline int64_t window_start_us = 0;
#endif

#if CONFIG_HOLOMATE_SPI_FLUSH_BLOCKING_WAIT
inline StaticSemaphore_t dma_semaphore_storage;
inline SemaphoreHandle_t dma_semaphore;

inline void WaitForDma(lv_display_t*) {
    // LVGL clears its flushing flag after the wait returns. The completion
    // token remains available when the interrupt arrives before this call.
    xSemaphoreTake(dma_semaphore, portMAX_DELAY);
}
#endif

#if CONFIG_DISPLAY_FPS_DIAGNOSTICS
inline void GifSubmitted(const GifFrameTiming& frame) {
    // Only touched by the LVGL task; no lock on the GIF hot path.
    gif_stages.Add(frame, gif.frames == 0);
    gif.Add(frame.submitted_us, frame.submitted_us - frame.start_us);
}

#endif

inline bool FlushComplete(esp_lcd_panel_io_handle_t, esp_lcd_panel_io_event_data_t*, void* ctx) {
#if CONFIG_DISPLAY_FPS_DIAGNOSTICS || !CONFIG_HOLOMATE_SPI_FLUSH_BLOCKING_WAIT
    auto* display = static_cast<lv_display_t*>(ctx);
#endif
#if CONFIG_DISPLAY_FPS_DIAGNOSTICS
    const bool last = lv_display_flush_is_last(display);
    const auto now = last ? esp_timer_get_time() : 0;
    portENTER_CRITICAL_ISR(&mux);
    ++strips;
    if (last) {
        refresh.Add(now);
    }
    portEXIT_CRITICAL_ISR(&mux);
#endif
#if CONFIG_HOLOMATE_SPI_FLUSH_BLOCKING_WAIT
    BaseType_t wake = pdFALSE;
    xSemaphoreGiveFromISR(dma_semaphore, &wake);
    // The SPI LCD driver does not consume the bool callback return value.
    if (wake == pdTRUE) {
        portYIELD_FROM_ISR();
    }
#else
    // Preserve esp_lvgl_port's original SPI completion behavior.
    lv_display_flush_ready(display);
#endif
    return false;
}

#if CONFIG_DISPLAY_FPS_DIAGNOSTICS
inline void Report(lv_timer_t*) {
    const auto now = esp_timer_get_time();
    const double seconds = (now - window_start_us) / 1000000.0;
    window_start_us = now;
    Samples done;
    uint32_t blocks;
    portENTER_CRITICAL(&mux);
    done = refresh;
    blocks = strips;
    refresh = {};
    refresh.last_us = done.last_us;
    strips = 0;
    portEXIT_CRITICAL(&mux);
    const auto submitted = gif;
    const auto stages = gif_stages;
    gif = {};
    gif_stages = {};
    gif.last_us = submitted.last_us;
    ESP_LOGI("DisplayFPS",
             "window=%.2fs gif=%.2ffps(%lu) gap_avg/max=%.1f/%.1fms "
             "gif_work_avg/max=%.1f/%.1fms refresh_done=%.2fHz(%lu) "
             "gap_avg/max=%.1f/%.1fms strips=%lu",
             seconds, submitted.frames / seconds, (unsigned long)submitted.frames,
             submitted.intervals ? submitted.interval_us / (1000.0 * submitted.intervals) : 0,
             submitted.max_interval_us / 1000.0,
             submitted.frames ? submitted.work_us / (1000.0 * submitted.frames) : 0,
             submitted.max_work_us / 1000.0, done.frames / seconds, (unsigned long)done.frames,
             done.intervals ? done.interval_us / (1000.0 * done.intervals) : 0,
             done.max_interval_us / 1000.0, (unsigned long)blocks);
    if (submitted.frames != 0) {
        const double divisor = 1000.0 * submitted.frames;
        ESP_LOGI("DisplayGIF",
                 "cpu=%dMHz source=%p size=%ux%u mixed=%d frames=%lu delay_min/max=%lu/%lums "
                 "decode_avg/max=%.1f/%.1fms canvas_avg/max=%.1f/%.1fms "
                 "submit_avg/max=%.1f/%.1fms due_late_avg/max=%.1f/%.1fms",
                 esp_clk_cpu_freq() / 1000000, stages.source, static_cast<unsigned>(stages.width),
                 static_cast<unsigned>(stages.height), stages.mixed_sources,
                 static_cast<unsigned long>(submitted.frames),
                 static_cast<unsigned long>(stages.delay_min_ms),
                 static_cast<unsigned long>(stages.delay_max_ms),
                 stages.decode.total_us / divisor, stages.decode.max_us / 1000.0,
                 stages.canvas.total_us / divisor, stages.canvas.max_us / 1000.0,
                 stages.submit.total_us / divisor, stages.submit.max_us / 1000.0,
                 stages.due_late.total_us / divisor, stages.due_late.max_us / 1000.0);
    }
}

#endif

inline lv_timer_t* Attach(esp_lcd_panel_io_handle_t io, lv_display_t* display) {
#if CONFIG_DISPLAY_FPS_DIAGNOSTICS
    window_start_us = esp_timer_get_time();
#endif
#if CONFIG_HOLOMATE_SPI_FLUSH_BLOCKING_WAIT
    dma_semaphore = xSemaphoreCreateBinaryStatic(&dma_semaphore_storage);
    lv_display_set_flush_wait_cb(display, WaitForDma);
#endif
    const esp_lcd_panel_io_callbacks_t callbacks = {.on_color_trans_done = FlushComplete};
    ESP_ERROR_CHECK(esp_lcd_panel_io_register_event_callbacks(io, &callbacks, display));
#if CONFIG_DISPLAY_FPS_DIAGNOSTICS
    ESP_LOGI("DisplayFPS",
             "Enabled; refresh_done counts last-strip DMA completion, NOT panel scan Hz");
    return lv_timer_create(Report, 5000, nullptr);
#else
    return nullptr;
#endif
}
}  // namespace DisplayFpsDiagnostics
#endif
