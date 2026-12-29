//
// Created by HAIRONG ZHU on 2026/7/30.
//

#include "wifi_sensing_module.h"

#include <algorithm>
#include <cstring>
#include <utility>
#include "esp_check.h"
#include "esp_wifi.h"

static const char *TAG = "WifiSensing";
static constexpr uint32_t MIN_MOTION_TIMEOUT_MS = 1000u; // 兜底至少 1 秒，避免前端清空输入框时灯闪一下秒灭

WifiSensing &WifiSensing::getInstance() {
    static WifiSensing instance;
    return instance;
}

void WifiSensing::setMotionDetectedCallback(std::function<void()> callback) {
    onMotionDetectedCallback = std::move(callback);
}

void WifiSensing::setMotionTimeCallback(std::function<void(bool)> callback) {
    onMotionTimeCallback = std::move(callback);

    // 如果定时器还没有创建，就创建一个新的定时器
    if (m_timer_handle == nullptr) {
        esp_timer_create_args_t timer_args = {};
        timer_args.callback = &WifiSensing::timer_timeout_cb;
        timer_args.arg = this;
        timer_args.name = "motion_timer";
        ESP_ERROR_CHECK_WITHOUT_ABORT(esp_timer_create(&timer_args, &m_timer_handle));
    }
}

void WifiSensing::setMotionTimeout(uint32_t timeout_ms) {
    m_timeout_ms = std::max(timeout_ms, MIN_MOTION_TIMEOUT_MS);

    if (m_timer_motion_active) {
        refreshMotionTimer(); // 如果有人，立刻刷新定时器，使用新的保持时间
    }
}

void WifiSensing::refreshMotionTimer() {
    if (m_timer_handle == nullptr) return;

    const uint64_t timeout_us = static_cast<uint64_t>(std::max(m_timeout_ms, MIN_MOTION_TIMEOUT_MS)) * 1000ULL;
    esp_timer_stop(m_timer_handle); // 忽略未运行时的 ESP_ERR_INVALID_STATE
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_timer_start_once(m_timer_handle, timeout_us));
}

void WifiSensing::timer_timeout_cb(void *arg) {
    auto *self = static_cast<WifiSensing *>(arg);
    if (!self) return;

    // 倒计时结束，说明很久没有检测到运动了
    self->m_timer_motion_active = false;

    if (self->onMotionTimeCallback) {
        self->onMotionTimeCallback(false);
    }
}

void WifiSensing::setSensitivity(float sensitivity) {
    m_sensitivity = std::clamp(sensitivity, 0.1f, 1.0f);
    if (s_hms != nullptr) {
        esp_wifi_sensing_fsm_channel_config_t ch_cfg;
        if (esp_wifi_sensing_fsm_get_channel_config(s_hms, s_ap_bssid, &ch_cfg) == ESP_OK) {
            ch_cfg.sensitivity = m_sensitivity;
            ESP_ERROR_CHECK_WITHOUT_ABORT(esp_wifi_sensing_fsm_set_channel_config(s_hms, s_ap_bssid, &ch_cfg));
        }
    }
}

void WifiSensing::start() {
    if (s_hms != nullptr) return;

    wifi_ap_record_t ap_info = {};
    ESP_RETURN_VOID_ON_ERROR(esp_wifi_sta_get_ap_info(&ap_info), TAG, "STA not connected, skip sensing start");
    memcpy(s_ap_bssid, ap_info.bssid, 6);

    esp_err_t ret = ESP_OK;
    esp_wifi_sensing_fsm_config_t cfg = DEFAULT_ESP_WIFI_SENSING_FSM_CONFIG();
    cfg.default_channel_config.sensitivity = m_sensitivity;

    ESP_GOTO_ON_ERROR(esp_wifi_sensing_fsm_create(&cfg, &s_hms), fail, TAG, "fsm_create failed");
    ESP_GOTO_ON_ERROR(esp_wifi_sensing_fsm_add_channel(s_hms, s_ap_bssid), fail, TAG, "add_channel failed");
    ESP_GOTO_ON_ERROR(esp_wifi_sensing_fsm_register_event_cb(s_hms, ESP_WIFI_SENSING_FSM_EVENT_ACTIVE, on_motion_event, this), fail, TAG, "register_cb failed");
    ESP_GOTO_ON_ERROR(esp_wifi_sensing_fsm_control(s_hms, ESP_WIFI_SENSING_FSM_CTRL_START, nullptr), fail, TAG, "fsm start failed");
    ESP_GOTO_ON_ERROR(esp_wifi_sensing_fsm_ping_router_start(s_hms), fail, TAG, "ping_router_start failed");
    return;

fail:
    (void)ret;
    stop();
}

void WifiSensing::stop() {
    if (s_hms) {
        ESP_ERROR_CHECK_WITHOUT_ABORT(esp_wifi_sensing_fsm_ping_router_stop(s_hms));
        ESP_ERROR_CHECK_WITHOUT_ABORT(esp_wifi_sensing_fsm_control(s_hms, ESP_WIFI_SENSING_FSM_CTRL_STOP, nullptr));
        ESP_ERROR_CHECK_WITHOUT_ABORT(esp_wifi_sensing_fsm_delete(s_hms));
        s_hms = nullptr;
    }

    if (m_timer_handle) {
        esp_timer_stop(m_timer_handle);
    }
    m_timer_motion_active = false;
}

void WifiSensing::on_motion_event(esp_wifi_sensing_fsm_handle_t handle, const uint8_t peer_mac[6],
                                  esp_wifi_sensing_fsm_event_t event, uint32_t data, void *usr_data) {
    auto *self = static_cast<WifiSensing *>(usr_data);
    if (!self || self->s_hms == nullptr) return;

    if (event == ESP_WIFI_SENSING_FSM_EVENT_ACTIVE) {
        if (self->onMotionDetectedCallback) {
            self->onMotionDetectedCallback();
        }
        if (self->onMotionTimeCallback) {
            // 如果之前是“没人”状态，现在变“有人”了，才通知用户 true，防止重复疯狂调用开灯
            if (!self->m_timer_motion_active) {
                self->m_timer_motion_active = true;
                self->onMotionTimeCallback(true);
            }
            self->refreshMotionTimer(); // 发现一次运动就刷新定时器，保持“有人”状态
        }
    } else if (event == ESP_WIFI_SENSING_FSM_EVENT_INACTIVE) {
        // 可以在这里处理不活动事件，例如关闭灯光等
    }
}

WifiSensing::~WifiSensing() {
    stop();
    if (m_timer_handle) {
        esp_timer_delete(m_timer_handle);
        m_timer_handle = nullptr;
    }
}
