//
// Created by HAIRONG ZHU on 2026/7/30.
//

#ifndef TEST_WIFI_SENSING_MODULE_H
#define TEST_WIFI_SENSING_MODULE_H

#include "esp_timer.h"
#include "esp_wifi_sensing.h"
#include "functional"


class WifiSensing {
public:
    static WifiSensing& getInstance();
    WifiSensing(const WifiSensing&) = delete;
    WifiSensing& operator=(const WifiSensing&) = delete;

    // 设置检测到走动/大动作时的回调函数
    void setMotionDetectedCallback(std::function<void()> callback);

    // 检测到有运动，带保持时间
    void setMotionTimeCallback(std::function<void(bool)> callback);
    void setMotionTimeout(uint32_t timeout_ms);

    [[nodiscard]] bool getMotionTimeState() const { return m_timer_motion_active; }

    // 设置灵敏度 (0.1 ~ 1.0)，运行中可实时更新
    void setSensitivity(float sensitivity);

    // 是否正在运行
    [[nodiscard]] bool isRunning() const { return s_hms != nullptr; }

    // 启动 WiFi 感知模块
    void start();

    // 停止 WiFi 感知模块
    void stop();

    ~WifiSensing();

private:
    WifiSensing() = default;
    float m_sensitivity = 0.5f;   // 缓存灵敏度，start() 时使用

    esp_wifi_sensing_fsm_handle_t s_hms = nullptr;
    uint8_t s_ap_bssid[6] = {};

    std::function<void()> onMotionDetectedCallback;

    std::function<void(bool)> onMotionTimeCallback;
    uint32_t m_timeout_ms = 0; // 用户设置的超时时间
    esp_timer_handle_t m_timer_handle = nullptr; // 定时器句柄
    bool m_timer_motion_active = false; // 当前是否已经是“有人”状态
    static void timer_timeout_cb(void *arg);

    static void on_motion_event(esp_wifi_sensing_fsm_handle_t handle,
                                const uint8_t peer_mac[6],
                                esp_wifi_sensing_fsm_event_t event,
                                uint32_t data,
                                void *usr_data);
    void refreshMotionTimer();
};


#endif //TEST_WIFI_SENSING_MODULE_H
