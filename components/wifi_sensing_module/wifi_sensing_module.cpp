//
// Created by HAIRONG ZHU on 2026/7/30.
//

#include "wifi_sensing_module.h"

#include <utility>
#include <cstring>
#include "esp_wifi.h"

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

        ESP_ERROR_CHECK(esp_timer_create(&timer_args, &m_timer_handle));
    }
}

void WifiSensing::setMotionTimeout(uint32_t timeout_ms) {
    m_timeout_ms = timeout_ms;

    if (m_timer_motion_active) {
        refreshMotionTimer(); // 如果有人，立刻刷新定时器，使用新得保持时间
    }
}

void WifiSensing::refreshMotionTimer() {
    if (m_timer_handle == nullptr) {
        return;
    }

    const uint64_t timeout_us = m_timeout_ms * 1000ULL;

    // 如果正在跑，就重置定时器；如果没在跑，就单次启动
    if (esp_timer_is_active(m_timer_handle)) {
        ESP_ERROR_CHECK(esp_timer_restart(m_timer_handle, timeout_us));
    } else {
        ESP_ERROR_CHECK(esp_timer_start_once(m_timer_handle, timeout_us));
    }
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
    m_sensitivity = sensitivity;
    if (s_hms != nullptr) {
        esp_wifi_sensing_fsm_channel_config_t ch_cfg;
        esp_err_t err = esp_wifi_sensing_fsm_get_channel_config(s_hms, s_ap_bssid, &ch_cfg);
        if (err == ESP_OK) {
            ch_cfg.sensitivity = sensitivity;
            ESP_ERROR_CHECK(esp_wifi_sensing_fsm_set_channel_config(s_hms, s_ap_bssid, &ch_cfg));
        }
    }
}

void WifiSensing::start() {
    if (s_hms != nullptr) {
        return; // 如果已经启动了，就不再重复启动
    }

    wifi_ap_record_t ap_info = {};
    ESP_ERROR_CHECK(esp_wifi_sta_get_ap_info(&ap_info));
    memcpy(s_ap_bssid, ap_info.bssid, 6);

    // 配置并启动雷达 (FSM)
    esp_wifi_sensing_fsm_config_t cfg = DEFAULT_ESP_WIFI_SENSING_FSM_CONFIG();
    cfg.default_channel_config.sensitivity = m_sensitivity;
    ESP_ERROR_CHECK(esp_wifi_sensing_fsm_create(&cfg, &s_hms));
    ESP_ERROR_CHECK(esp_wifi_sensing_fsm_add_channel(s_hms, s_ap_bssid));

    ESP_ERROR_CHECK(
        esp_wifi_sensing_fsm_register_event_cb(
            s_hms, ESP_WIFI_SENSING_FSM_EVENT_ACTIVE, on_motion_event,this
        )
    );

    ESP_ERROR_CHECK(esp_wifi_sensing_fsm_control(s_hms, ESP_WIFI_SENSING_FSM_CTRL_START, nullptr));
    ESP_ERROR_CHECK(esp_wifi_sensing_fsm_ping_router_start(s_hms));
}

void WifiSensing::stop() {
    if (s_hms) {
        ESP_ERROR_CHECK(esp_wifi_sensing_fsm_control(s_hms, ESP_WIFI_SENSING_FSM_CTRL_STOP, nullptr));
        ESP_ERROR_CHECK(esp_wifi_sensing_fsm_ping_router_stop(s_hms));
        ESP_ERROR_CHECK(esp_wifi_sensing_fsm_delete(s_hms));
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
