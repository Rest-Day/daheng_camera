// 帧数据容器与像素格式转换、落盘工具。
// 本层不依赖 OpenCV：采集与分析解耦，Ubuntu 侧换 CMake 目标即可复用同一份代码。
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace cam {

// 采集到的一帧原始数据（已从相机 buffer 拷贝出来，生命周期独立）。
struct Frame {
    int width = 0;
    int height = 0;
    int32_t pixel_format = 0;     // GX_PIXEL_FORMAT_* 常量值
    uint64_t frame_id = 0;        // 相机给的帧号
    uint64_t timestamp_ns = 0;    // 相机给的时间戳（ns）
    uint64_t host_ms = 0;         // 主机侧收到该帧的时刻（ms，since epoch）
    std::vector<uint8_t> data;    // 紧凑排列的原始像素

    bool empty() const { return width <= 0 || height <= 0 || data.empty(); }
    size_t bytes() const { return data.size(); }
};

// 把 GX_PIXEL_FORMAT_* 转成可读名字，用于日志。
const char* pixelFormatName(int32_t pixel_format);

// 转换：Bayer/Mono8/RGB8/BGR8 -> 8bit 灰度。不支持时返回 false 并写 err。
bool toGray8(const Frame& frame, std::vector<uint8_t>& out, std::string* err);

// 转换：Bayer/Mono8/RGB8/BGR8 -> 24bit BGR（OpenCV/Windows 原生顺序）。
bool toBgr24(const Frame& frame, std::vector<uint8_t>& out, std::string* err);

// 落盘：PGM(P5, 灰度) / BMP(24bit, 行 4 字节对齐, 自底向上)。
bool savePgm(const std::string& path, const std::vector<uint8_t>& gray, int width, int height,
             std::string* err);
bool saveBmp24(const std::string& path, const std::vector<uint8_t>& bgr, int width, int height,
               std::string* err);

// 依像素格式自动选择存图方式：彩色存 BMP，灰度存 PGM。
bool saveFrame(const std::string& dir, const std::string& stem, const Frame& frame,
               std::string* out_path, std::string* err);

}  // namespace cam
