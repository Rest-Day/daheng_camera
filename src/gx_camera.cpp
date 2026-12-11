#include "gx_camera.h"

#include <algorithm>
#include <chrono>
#include <cstring>

#include "GxIAPI.h"
#include "GxIAPILegacy.h"
#include "GxPixelFormat.h"
#include "sdk_env.h"

namespace cam {
namespace {

int64_t nowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

std::string toStr(const char* buf, size_t n) {
    size_t len = 0;
    while (len < n && buf[len] != 0) ++len;
    return std::string(buf, len);
}

std::string trim(const std::string& s) {
    const char* ws = " \t\r\n";
    const size_t b = s.find_first_not_of(ws);
    if (b == std::string::npos) return "";
    const size_t e = s.find_last_not_of(ws);
    return s.substr(b, e - b + 1);
}

std::string upper(std::string s) {
    for (char& c : s) c = static_cast<char>(::toupper(static_cast<unsigned char>(c)));
    return s;
}

int s_lib_refs = 0;
std::mutex s_lib_mu;

}  // namespace

const char* deviceClassName(int cls) {
    switch (cls) {
        case GX_DEVICE_CLASS_UNKNOWN: return "Unknown";
        case GX_DEVICE_CLASS_USB2: return "USB2";
        case GX_DEVICE_CLASS_GEV: return "GigE";
        case GX_DEVICE_CLASS_U3V: return "USB3";
        case GX_DEVICE_CLASS_SMART: return "Smart";
        case GX_DEVICE_CLASS_CXP: return "CXP";
        default: return "Other";
    }
}

GxCamera::GxCamera() = default;

GxCamera::~GxCamera() { close(); }

bool GxCamera::libInit(std::string* err) {
    std::lock_guard<std::mutex> lk(s_lib_mu);
    if (s_lib_refs > 0) {
        ++s_lib_refs;
        return true;
    }
    // GxIAPI 需要 GenTL 生产者路径；父进程环境不完整时先补齐（幂等）
    prepareSdkEnvironment(nullptr);

    const GX_STATUS st = GXInitLib();
    if (st != GX_STATUS_SUCCESS) {
        char text[512] = {0};
        size_t size = sizeof(text);
        GX_STATUS code = st;
        GXGetLastError(&code, text, &size);
        if (err) {
            *err = "GXInitLib 失败，status=" + std::to_string(static_cast<int>(st));
            if (text[0]) *err += std::string("，") + text;
        }
        return false;
    }
    s_lib_refs = 1;
    return true;
}

void GxCamera::libUninit() {
    std::lock_guard<std::mutex> lk(s_lib_mu);
    if (s_lib_refs <= 0) return;
    if (--s_lib_refs == 0) GXCloseLib();
}

std::vector<DeviceInfo> GxCamera::enumerate(std::string* err) {
    std::vector<DeviceInfo> out;
    uint32_t count = 0;
    GX_STATUS st = GXUpdateDeviceList(&count, 1000);
    if (st != GX_STATUS_SUCCESS) {
        if (err) *err = "GXUpdateDeviceList 失败，status=" + std::to_string(static_cast<int>(st));
        return out;
    }
    if (count == 0) return out;

    std::vector<GX_DEVICE_BASE_INFO> infos(count);
    size_t buf_size = infos.size() * sizeof(GX_DEVICE_BASE_INFO);
    st = GXGetAllDeviceBaseInfo(infos.data(), &buf_size);
    if (st != GX_STATUS_SUCCESS) {
        if (err) *err = "GXGetAllDeviceBaseInfo 失败，status=" + std::to_string(static_cast<int>(st));
        return out;
    }
    const size_t got = std::min<size_t>(count, buf_size / sizeof(GX_DEVICE_BASE_INFO));
    for (size_t i = 0; i < got; ++i) {
        DeviceInfo d;
        d.vendor = toStr(infos[i].szVendorName, sizeof(infos[i].szVendorName));
        d.model = toStr(infos[i].szModelName, sizeof(infos[i].szModelName));
        d.serial = toStr(infos[i].szSN, sizeof(infos[i].szSN));
        d.display_name = toStr(infos[i].szDisplayName, sizeof(infos[i].szDisplayName));
        d.device_class = infos[i].deviceClass;
        out.push_back(std::move(d));
    }
    return out;
}

bool GxCamera::gxOk(int status, const char* what, std::string* err) const {
    if (status == GX_STATUS_SUCCESS) return true;
    char text[512] = {0};
    size_t size = sizeof(text);
    GX_STATUS code = static_cast<GX_STATUS>(status);
    if (GXGetLastError(&code, text, &size) != GX_STATUS_SUCCESS) text[0] = '\0';
    if (err) {
        *err = std::string(what) + " 失败，status=" + std::to_string(static_cast<int>(status));
        if (text[0]) *err += std::string("，") + text;
    }
    return false;
}

bool GxCamera::setEnumString(const char* name, const char* value, bool required, std::string* err) {
    const GX_STATUS st = GXSetEnumValueByString(dev_, name, value);
    if (st == GX_STATUS_SUCCESS) return true;
    if (required) {
        std::string detail;
        gxOk(st, name, &detail);
        if (err) *err = detail;
        return false;
    }
    return true;  // 可选节点不支持时静默跳过
}

void GxCamera::recordError(const std::string& msg) {
    std::lock_guard<std::mutex> lk(err_mu_);
    last_error_ = msg;
}

bool GxCamera::applyConfig(const CameraConfig& cfg, std::string* err) {
    // 1) 采集模式：连续
    setEnumString("AcquisitionMode", "Continuous", false, nullptr);

    // 2) 像素格式
    if (!cfg.pixel_format.empty()) {
        if (!setEnumString("PixelFormat", cfg.pixel_format.c_str(), true, err)) return false;
    }

    // 3) ROI：先设偏移再设宽高（未配置偏移时归零，避免残留偏移导致 Width 越界）
    if (cfg.width > 0 && cfg.height > 0) {
        GXSetIntValue(dev_, "OffsetX", cfg.offset_x >= 0 ? cfg.offset_x : 0);
        GXSetIntValue(dev_, "OffsetY", cfg.offset_y >= 0 ? cfg.offset_y : 0);
        std::string detail;
        if (!gxOk(GXSetIntValue(dev_, "Width", cfg.width), "设置 Width", &detail)) {
            if (err) *err = detail + "（先确认该机型支持的 ROI 范围）";
            return false;
        }
        if (!gxOk(GXSetIntValue(dev_, "Height", cfg.height), "设置 Height", &detail)) {
            if (err) *err = detail;
            return false;
        }
    }

    // 4) 曝光与增益：先关自动
    if (cfg.exposure_us >= 0.0) {
        setEnumString("ExposureAuto", "Off", false, nullptr);
        std::string detail;
        if (!gxOk(GXSetFloatValue(dev_, "ExposureTime", cfg.exposure_us), "设置 ExposureTime",
                  &detail)) {
            if (err) *err = detail;
            return false;
        }
    }
    if (cfg.gain_db >= 0.0) {
        setEnumString("GainAuto", "Off", false, nullptr);
        std::string detail;
        if (!gxOk(GXSetFloatValue(dev_, "Gain", cfg.gain_db), "设置 Gain", &detail)) {
            if (err) *err = detail;
            return false;
        }
    }

    // 4.5) Gamma：可选节点，不支持时跳过（1.0 = 线性）
    if (cfg.gamma >= 0.0) GXSetFloatValue(dev_, "Gamma", cfg.gamma);

    // 4.6) 固定帧率：必须先使能再给值，且要在曝光之后设（曝光过长会钳住帧率上限）
    if (cfg.frame_rate_enable) {
        GXSetBoolValue(dev_, "AcquisitionFrameRateEnable", true);
        if (cfg.frame_rate > 0.0) {
            std::string detail;
            if (!gxOk(GXSetFloatValue(dev_, "AcquisitionFrameRate", cfg.frame_rate),
                      "设置 AcquisitionFrameRate", &detail)) {
                if (err) *err = detail + "（曝光时间过长会限制帧率上限，先降曝光）";
                return false;
            }
        }
    }

    // 5) 触发模式
    if (cfg.software_trigger) {
        if (!setEnumString("TriggerMode", "On", true, err)) return false;
        if (!setEnumString("TriggerSource", "Software", true, err)) return false;
    } else {
        setEnumString("TriggerMode", "Off", false, nullptr);
    }

    // 6) 流层 buffer 策略（拿不到流句柄不致命）
    GX_DS_HANDLE ds = nullptr;
    if (GXGetDataStreamHandleFromDev(dev_, 0, &ds) == GX_STATUS_SUCCESS && ds != nullptr) {
        dstream_ = ds;
        GXSetEnumValueByString(dstream_, "StreamBufferHandlingMode", "OldestFirst");
    }
    if (cfg.buffer_count > 0) GXSetAcqusitionBufferNumber(dev_, static_cast<uint64_t>(cfg.buffer_count));

    return true;
}

bool GxCamera::open(const CameraConfig& cfg, std::string* err) {
    if (dev_ != nullptr) {
        if (err) *err = "相机已经打开";
        return false;
    }

    std::vector<DeviceInfo> devices = enumerate(err);
    if (devices.empty()) {
        if (err && err->empty()) *err = "未枚举到任何相机（检查供电、USB3 口、网线/IP 段）";
        return false;
    }

    const DeviceInfo* target = nullptr;
    if (!cfg.serial.empty()) {
        const std::string want = upper(trim(cfg.serial));
        for (const auto& d : devices) {
            if (upper(trim(d.serial)) == want) {
                target = &d;
                break;
            }
        }
        if (target == nullptr) {
            if (err) *err = "没有序列号为 " + cfg.serial + " 的相机";
            return false;
        }
    } else {
        if (cfg.index < 0 || cfg.index >= static_cast<int>(devices.size())) {
            if (err) *err = "设备序号越界，共 " + std::to_string(devices.size()) + " 台";
            return false;
        }
        target = &devices[static_cast<size_t>(cfg.index)];
    }

    GX_OPEN_PARAM open_param;
    std::memset(&open_param, 0, sizeof(open_param));
    open_param.pszContent = const_cast<char*>(target->serial.c_str());
    open_param.openMode = GX_OPEN_SN;
    open_param.accessMode = GX_ACCESS_EXCLUSIVE;

    GX_DEV_HANDLE dev = nullptr;
    std::string detail;
    if (!gxOk(GXOpenDevice(&open_param, &dev), "GXOpenDevice", &detail)) {
        if (err) *err = detail;
        return false;
    }
    dev_ = dev;
    serial_ = target->serial;

    if (!applyConfig(cfg, err)) {
        close();
        return false;
    }

    capacity_ = static_cast<size_t>(std::max(1, cfg.ring_capacity));
    dq_timeout_ms_ = cfg.dq_timeout_ms ? cfg.dq_timeout_ms : 1000;
    return true;
}

bool GxCamera::start(std::string* err) {
    if (dev_ == nullptr) {
        if (err) *err = "相机尚未打开";
        return false;
    }
    if (started_.exchange(true)) return true;

    std::string detail;
    if (!gxOk(GXSetCommandValue(dev_, "AcquisitionStart"), "AcquisitionStart", &detail)) {
        started_ = false;
        if (err) *err = detail;
        return false;
    }

    {
        std::lock_guard<std::mutex> lk(stat_mu_);
        stats_ = CaptureStats{};
        fps_window_frames_ = 0;
        fps_window_start_ms_ = nowMs();
        last_frame_ms_ = 0;
    }
    {
        std::lock_guard<std::mutex> lk(mu_);
        queue_.clear();
    }

    running_ = true;
    worker_ = std::thread(&GxCamera::captureLoop, this);
    return true;
}

void GxCamera::captureLoop() {
    while (running_) {
        PGX_FRAME_BUFFER fb = nullptr;
        const GX_STATUS st = GXDQBuf(dev_, &fb, dq_timeout_ms_);
        if (st == GX_STATUS_TIMEOUT) {
            std::lock_guard<std::mutex> lk(stat_mu_);
            ++stats_.timeouts;
            continue;
        }
        if (st != GX_STATUS_SUCCESS) {
            std::string detail;
            gxOk(st, "GXDQBuf", &detail);
            recordError(detail);
            std::lock_guard<std::mutex> lk(stat_mu_);
            ++stats_.errors;
            continue;
        }
        if (fb == nullptr) continue;

        if (fb->nStatus != GX_FRAME_STATUS_SUCCESS) {
            std::lock_guard<std::mutex> lk(stat_mu_);
            ++stats_.errors;
            GXQBuf(dev_, fb);
            continue;
        }

        Frame f;
        f.width = fb->nWidth;
        f.height = fb->nHeight;
        f.pixel_format = fb->nPixelFormat;
        f.frame_id = fb->nFrameID;
        f.timestamp_ns = fb->nTimestamp;
        f.host_ms = static_cast<uint64_t>(nowMs());
        if (fb->pImgBuf != 0 && fb->nImgSize > 0) {
            const auto* src = reinterpret_cast<const uint8_t*>(static_cast<intptr_t>(fb->pImgBuf));
            f.data.assign(src, src + fb->nImgSize);
        }
        GXQBuf(dev_, fb);  // 先归还 buffer，后续处理不再持有相机资源

        if (f.empty()) {
            std::lock_guard<std::mutex> lk(stat_mu_);
            ++stats_.errors;
            continue;
        }

        {
            std::lock_guard<std::mutex> lk(stat_mu_);
            const int64_t t = nowMs();
            if (last_frame_ms_ != 0) stats_.last_interval_ms = static_cast<double>(t - last_frame_ms_);
            last_frame_ms_ = t;
            stats_.bytes += f.bytes();
            ++fps_window_frames_;
            const int64_t elapsed = t - fps_window_start_ms_;
            if (elapsed >= 1000) {
                stats_.fps = static_cast<double>(fps_window_frames_) * 1000.0 / static_cast<double>(elapsed);
                fps_window_frames_ = 0;
                fps_window_start_ms_ = t;
            }
        }

        {
            std::lock_guard<std::mutex> lk(mu_);
            while (queue_.size() >= capacity_) {
                queue_.pop_front();
                std::lock_guard<std::mutex> st_lk(stat_mu_);
                ++stats_.dropped;
            }
            queue_.push_back(std::move(f));
        }
        cv_.notify_one();
    }
}

void GxCamera::stop() {
    const bool was_running = running_.exchange(false);
    if (was_running && worker_.joinable()) worker_.join();
    cv_.notify_all();

    if (started_.exchange(false)) GXSetCommandValue(dev_, "AcquisitionStop");

    std::lock_guard<std::mutex> lk(stat_mu_);
    stats_.fps = 0.0;
}

void GxCamera::close() {
    stop();
    if (dev_ != nullptr) {
        GXCloseDevice(static_cast<GX_DEV_HANDLE>(dev_));
        dev_ = nullptr;
    }
    dstream_ = nullptr;
}

bool GxCamera::getFrame(Frame& out, int timeout_ms) {
    std::unique_lock<std::mutex> lk(mu_);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    if (!cv_.wait_until(lk, deadline, [this] { return !queue_.empty() || !running_; })) return false;
    if (queue_.empty()) return false;
    out = std::move(queue_.front());
    queue_.pop_front();
    {
        std::lock_guard<std::mutex> st_lk(stat_mu_);
        ++stats_.frames;
    }
    return true;
}

bool GxCamera::sendSoftwareTrigger(std::string* err) {
    if (dev_ == nullptr) {
        if (err) *err = "相机尚未打开";
        return false;
    }
    return gxOk(GXSetCommandValue(dev_, "TriggerSoftware"), "TriggerSoftware", err);
}

CaptureStats GxCamera::stats() const {
    std::lock_guard<std::mutex> lk(stat_mu_);
    return stats_;
}

}  // namespace cam
