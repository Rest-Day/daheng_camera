// 大恒 Galaxy 相机连续采集封装（GxIAPI C 接口）。
// 线程模型：库/设备归调用线程所有；采集线程只负责 DQBuf → 拷贝 → 入队 → QBuf。
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "frame.h"

namespace cam {

struct DeviceInfo {
    std::string serial;
    std::string model;
    std::string vendor;
    std::string display_name;
    int device_class = 0;  // GX_DEVICE_CLASS_* 数值
};

const char* deviceClassName(int device_class);

struct CaptureStats {
    uint64_t frames = 0;      // 成功拿到并交给调用方的帧数
    uint64_t dropped = 0;     // 队列满被丢弃的帧
    uint64_t timeouts = 0;    // DQBuf 超时次数
    uint64_t errors = 0;      // 异常帧/接口报错次数
    double fps = 0.0;         // 最近一秒的实测帧率
    double last_interval_ms = 0.0;
    uint64_t bytes = 0;       // 累计原始字节
};

struct CameraConfig {
    std::string serial;        // 空 = 用第一台
    int index = 0;             // serial 为空时按序号选
    int width = 0;             // 0 = 保持设备当前值
    int height = 0;
    int offset_x = -1;         // < 0 = 设 ROI 前归零；>= 0 = 写该偏移
    int offset_y = -1;
    std::string pixel_format;  // 空 = 保持设备当前值，如 Mono8 / BayerRG8 / RGB8
    double exposure_us = -1.0; // < 0 = 不修改
    double gain_db = -1.0;     // < 0 = 不修改
    double gamma = -1.0;       // < 0 = 不修改（1.0 = 线性）
    bool frame_rate_enable = false;  // true = 使能固定帧率
    double frame_rate = 0.0;   // <= 0 = 不修改；单位 fps
    bool software_trigger = false;  // true = 软触发模式（默认连续）
    int buffer_count = 8;      // 采集 buffer 数
    int ring_capacity = 4;     // 输出队列长度（超出丢最旧）
    uint32_t dq_timeout_ms = 1000;
};

class GxCamera {
public:
    GxCamera();
    ~GxCamera();

    GxCamera(const GxCamera&) = delete;
    GxCamera& operator=(const GxCamera&) = delete;

    // GxIAPI 库级初始化（进程内只做一次）。
    static bool libInit(std::string* err);
    static void libUninit();

    static std::vector<DeviceInfo> enumerate(std::string* err);

    bool open(const CameraConfig& cfg, std::string* err);
    bool start(std::string* err);
    void stop();
    void close();

    // 阻塞取一帧；超时返回 false 且不写 err（正常现象）。
    bool getFrame(Frame& out, int timeout_ms);

    // 产生一次软触发（software_trigger 模式下用）。
    bool sendSoftwareTrigger(std::string* err);

    CaptureStats stats() const;
    const std::string& serial() const { return serial_; }
    const std::string& lastError() const { return last_error_; }

private:
    void captureLoop();
    bool applyConfig(const CameraConfig& cfg, std::string* err);
    bool setEnumString(const char* name, const char* value, bool required, std::string* err);
    void recordError(const std::string& msg);
    bool gxOk(int status, const char* what, std::string* err) const;

    void* dev_ = nullptr;   // GX_DEV_HANDLE
    void* dstream_ = nullptr;  // GX_DS_HANDLE
    std::string serial_;

    std::thread worker_;
    std::atomic<bool> running_{false};
    std::atomic<bool> started_{false};

    mutable std::mutex mu_;
    std::condition_variable cv_;
    std::deque<Frame> queue_;
    size_t capacity_ = 4;

    mutable std::mutex stat_mu_;
    CaptureStats stats_;
    uint64_t fps_window_frames_ = 0;
    int64_t fps_window_start_ms_ = 0;
    int64_t last_frame_ms_ = 0;

    mutable std::mutex err_mu_;
    std::string last_error_;
    uint32_t dq_timeout_ms_ = 1000;
};

}  // namespace cam
