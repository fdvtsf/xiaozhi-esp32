#pragma once

#include "sdkconfig.h"

#if CONFIG_RESPONSE_LATENCY_DIAGNOSTICS
#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>

#include <cstdint>

// Device-side timing for regular question/reply turns. The protocol has no
// response ID, so associate audio with the most recently received TTS start.
class ResponseLatencyDiagnostics {
public:
    void OnVadChange(bool speaking) {
        portENTER_CRITICAL(&mux_);
        pending_.vad_end_us = speaking ? 0 : esp_timer_get_time();
        portEXIT_CRITICAL(&mux_);
    }

    void OnFinalStt() {
        portENTER_CRITICAL(&mux_);
        pending_.stt_us = esp_timer_get_time();
        portEXIT_CRITICAL(&mux_);
    }

    void OnTtsStart() {
        portENTER_CRITICAL(&mux_);
        if (++sequence_ == 0) {
            ++sequence_;  // Zero marks packets unrelated to a measured reply.
        }
        active_ = pending_;
        pending_ = {};
        active_.id = sequence_;
        active_.tts_start_us = esp_timer_get_time();
        portEXIT_CRITICAL(&mux_);
    }

    uint32_t OnTtsPacket() {
        portENTER_CRITICAL(&mux_);
        const uint32_t id = active_.id;
        if (id != 0 && active_.packet_us == 0) {
            active_.packet_us = esp_timer_get_time();
        }
        portEXIT_CRITICAL(&mux_);
        return id;
    }

    bool OnFirstPcm(uint32_t id, int64_t pcm_us) {
        portENTER_CRITICAL(&mux_);
        const bool matched = id != 0 && active_.id == id;
        if (matched) {
            active_.pcm_us = pcm_us;
            completed_ = active_;
            active_ = {};
        }
        portEXIT_CRITICAL(&mux_);
        return matched;
    }

    void Reset() {
        portENTER_CRITICAL(&mux_);
        pending_ = {};
        active_ = {};
        portEXIT_CRITICAL(&mux_);
    }

    void Report() {
        portENTER_CRITICAL(&mux_);
        const Sample sample = completed_;
        completed_ = {};
        portEXIT_CRITICAL(&mux_);
        if (sample.id == 0) {
            return;
        }
        ESP_LOGI("ResponseLatency",
                 "turn=%lu ms vad_to_stt=%lld stt_to_tts_start=%lld tts_start_to_packet=%lld "
                 "packet_to_pcm=%lld vad_to_pcm=%lld",
                 static_cast<unsigned long>(sample.id), ElapsedMs(sample.vad_end_us, sample.stt_us),
                 ElapsedMs(sample.stt_us, sample.tts_start_us),
                 ElapsedMs(sample.tts_start_us, sample.packet_us),
                 ElapsedMs(sample.packet_us, sample.pcm_us),
                 ElapsedMs(sample.vad_end_us, sample.pcm_us));
    }

private:
    struct Sample {
        uint32_t id = 0;
        int64_t vad_end_us = 0;
        int64_t stt_us = 0;
        int64_t tts_start_us = 0;
        int64_t packet_us = 0;
        int64_t pcm_us = 0;
    };

    // Missing or out-of-order markers (e.g. server STT before local VAD ends).
    static long long ElapsedMs(int64_t start, int64_t end) {
        return start > 0 && end >= start ? (end - start) / 1000 : -1;
    }

    portMUX_TYPE mux_ = portMUX_INITIALIZER_UNLOCKED;
    uint32_t sequence_ = 0;
    Sample pending_;
    Sample active_;
    Sample completed_;
};
#endif
