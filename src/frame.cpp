#include "frame.h"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>

#include "GxIAPI.h"
#include "GxPixelFormat.h"

namespace cam {
namespace {

// Bayer 排列：记录 (0,0) 处的颜色，其余按 2x2 周期推。
enum class BayerPattern { RG, GR, GB, BG, None };

// 返回 0=R, 1=G, 2=B
inline int nativeColor(BayerPattern p, int y, int x) {
    const bool evenY = ((y & 1) == 0);
    const bool evenX = ((x & 1) == 0);
    switch (p) {
        case BayerPattern::RG:  // R G / G B
            if (evenY && evenX) return 0;
            if (!evenY && !evenX) return 2;
            return 1;
        case BayerPattern::GR:  // G R / B G
            if (evenY && evenX) return 1;
            if (evenY && !evenX) return 0;
            if (!evenY && evenX) return 2;
            return 1;
        case BayerPattern::GB:  // G B / R G
            if (evenY && evenX) return 1;
            if (evenY && !evenX) return 2;
            if (!evenY && evenX) return 0;
            return 1;
        case BayerPattern::BG:  // B G / G R
            if (evenY && evenX) return 2;
            if (!evenY && !evenX) return 0;
            return 1;
        default:
            return 1;
    }
}

BayerPattern bayerPatternOf(int32_t fmt) {
    switch (fmt) {
        case GX_PIXEL_FORMAT_BAYER_RG8: return BayerPattern::RG;
        case GX_PIXEL_FORMAT_BAYER_GR8: return BayerPattern::GR;
        case GX_PIXEL_FORMAT_BAYER_GB8: return BayerPattern::GB;
        case GX_PIXEL_FORMAT_BAYER_BG8: return BayerPattern::BG;
        default: return BayerPattern::None;
    }
}

inline int clampInt(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

// 邻域取某颜色通道：先看 4 邻域，取不到再退到对角 4 邻域
// （Bayer 里与当前像素同色的样本恰好只在 2x2 的对角或同行同列，取决于通道）。
inline uint8_t sampleChannel(const uint8_t* raw, int w, int h, int y, int x, BayerPattern p,
                             int want) {
    if (nativeColor(p, y, x) == want) return raw[y * w + x];

    static const int dx4[4] = {1, -1, 0, 0};
    static const int dy4[4] = {0, 0, 1, -1};
    static const int dxd[4] = {1, 1, -1, -1};
    static const int dyd[4] = {1, -1, 1, -1};

    for (int pass = 0; pass < 2; ++pass) {
        const int* dx = pass == 0 ? dx4 : dxd;
        const int* dy = pass == 0 ? dy4 : dyd;
        int sum = 0, cnt = 0;
        for (int i = 0; i < 4; ++i) {
            const int nx = x + dx[i];
            const int ny = y + dy[i];
            if (nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
            if (nativeColor(p, ny, nx) != want) continue;
            sum += raw[ny * w + nx];
            ++cnt;
        }
        if (cnt > 0) return static_cast<uint8_t>(sum / cnt);
    }
    return raw[y * w + x];
}

bool convertBayerToBgr(const Frame& f, BayerPattern p, std::vector<uint8_t>& out) {
    const int w = f.width, h = f.height;
    if (f.data.size() < static_cast<size_t>(w) * h) return false;
    out.resize(static_cast<size_t>(w) * h * 3);
    const uint8_t* raw = f.data.data();
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const uint8_t r = sampleChannel(raw, w, h, y, x, p, 0);
            const uint8_t g = sampleChannel(raw, w, h, y, x, p, 1);
            const uint8_t b = sampleChannel(raw, w, h, y, x, p, 2);
            uint8_t* dst = &out[(static_cast<size_t>(y) * w + x) * 3];
            dst[0] = b;
            dst[1] = g;
            dst[2] = r;
        }
    }
    return true;
}

bool writeAll(const std::string& path, const void* head, size_t head_size,
              const std::vector<uint8_t>& body, std::string* err) {
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        if (err) *err = "打开文件失败: " + path;
        return false;
    }
    ofs.write(static_cast<const char*>(head), static_cast<std::streamsize>(head_size));
    ofs.write(reinterpret_cast<const char*>(body.data()), static_cast<std::streamsize>(body.size()));
    if (!ofs) {
        if (err) *err = "写文件失败: " + path;
        return false;
    }
    return true;
}

void putLe16(uint8_t* p, uint16_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFF);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFF);
}
void putLe32(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFF);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFF);
    p[2] = static_cast<uint8_t>((v >> 16) & 0xFF);
    p[3] = static_cast<uint8_t>((v >> 24) & 0xFF);
}

}  // namespace

const char* pixelFormatName(int32_t fmt) {
    switch (fmt) {
        case GX_PIXEL_FORMAT_MONO8: return "Mono8";
        case GX_PIXEL_FORMAT_MONO10: return "Mono10";
        case GX_PIXEL_FORMAT_MONO12: return "Mono12";
        case GX_PIXEL_FORMAT_BAYER_RG8: return "BayerRG8";
        case GX_PIXEL_FORMAT_BAYER_GR8: return "BayerGR8";
        case GX_PIXEL_FORMAT_BAYER_GB8: return "BayerGB8";
        case GX_PIXEL_FORMAT_BAYER_BG8: return "BayerBG8";
        case GX_PIXEL_FORMAT_RGB8: return "RGB8";
        case GX_PIXEL_FORMAT_BGR8: return "BGR8";
        case GX_PIXEL_FORMAT_RGBA8: return "RGBA8";
        case GX_PIXEL_FORMAT_BGRA8: return "BGRA8";
        default: return "Unknown";
    }
}

bool toGray8(const Frame& f, std::vector<uint8_t>& out, std::string* err) {
    const int w = f.width, h = f.height;
    const size_t pixels = static_cast<size_t>(w) * h;
    if (f.data.size() < pixels) {
        if (err) *err = "帧数据长度不足";
        return false;
    }

    if (f.pixel_format == GX_PIXEL_FORMAT_MONO8) {
        out.assign(f.data.begin(), f.data.begin() + static_cast<std::ptrdiff_t>(pixels));
        return true;
    }

    const BayerPattern p = bayerPatternOf(f.pixel_format);
    if (p != BayerPattern::None) {
        // 灰度直接取绿色通道：Bayer 中 G 采样密度最高，噪声最小。
        out.resize(pixels);
        const uint8_t* raw = f.data.data();
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) out[static_cast<size_t>(y) * w + x] = sampleChannel(raw, w, h, y, x, p, 1);
        return true;
    }

    if (f.pixel_format == GX_PIXEL_FORMAT_RGB8 || f.pixel_format == GX_PIXEL_FORMAT_BGR8) {
        if (f.data.size() < pixels * 3) {
            if (err) *err = "彩色帧数据长度不足";
            return false;
        }
        out.resize(pixels);
        const bool rgb = (f.pixel_format == GX_PIXEL_FORMAT_RGB8);
        for (size_t i = 0; i < pixels; ++i) {
            const uint8_t* s = &f.data[i * 3];
            const int r = rgb ? s[0] : s[2];
            const int g = s[1];
            const int b = rgb ? s[2] : s[0];
            out[i] = static_cast<uint8_t>((299 * r + 587 * g + 114 * b) / 1000);
        }
        return true;
    }

    if (err) *err = std::string("暂不支持的像素格式: ") + pixelFormatName(f.pixel_format) +
                    "（可在参数里把 PixelFormat 设为 Mono8 或 BayerXX8）";
    return false;
}

bool toBgr24(const Frame& f, std::vector<uint8_t>& out, std::string* err) {
    const int w = f.width, h = f.height;
    const size_t pixels = static_cast<size_t>(w) * h;

    if (f.pixel_format == GX_PIXEL_FORMAT_MONO8) {
        if (f.data.size() < pixels) {
            if (err) *err = "帧数据长度不足";
            return false;
        }
        out.resize(pixels * 3);
        for (size_t i = 0; i < pixels; ++i) {
            const uint8_t v = f.data[i];
            out[i * 3 + 0] = v;
            out[i * 3 + 1] = v;
            out[i * 3 + 2] = v;
        }
        return true;
    }

    const BayerPattern p = bayerPatternOf(f.pixel_format);
    if (p != BayerPattern::None) {
        if (!convertBayerToBgr(f, p, out)) {
            if (err) *err = "Bayer 转换失败（数据长度不足）";
            return false;
        }
        return true;
    }

    if (f.pixel_format == GX_PIXEL_FORMAT_BGR8) {
        if (f.data.size() < pixels * 3) {
            if (err) *err = "彩色帧数据长度不足";
            return false;
        }
        out.assign(f.data.begin(), f.data.begin() + static_cast<std::ptrdiff_t>(pixels * 3));
        return true;
    }

    if (f.pixel_format == GX_PIXEL_FORMAT_RGB8) {
        if (f.data.size() < pixels * 3) {
            if (err) *err = "彩色帧数据长度不足";
            return false;
        }
        out.resize(pixels * 3);
        for (size_t i = 0; i < pixels; ++i) {
            out[i * 3 + 0] = f.data[i * 3 + 2];
            out[i * 3 + 1] = f.data[i * 3 + 1];
            out[i * 3 + 2] = f.data[i * 3 + 0];
        }
        return true;
    }

    if (err) *err = std::string("暂不支持的像素格式: ") + pixelFormatName(f.pixel_format);
    return false;
}

bool savePgm(const std::string& path, const std::vector<uint8_t>& gray, int width, int height,
             std::string* err) {
    if (width <= 0 || height <= 0 ||
        gray.size() < static_cast<size_t>(width) * static_cast<size_t>(height)) {
        if (err) *err = "灰度图尺寸非法";
        return false;
    }
    char head[64];
    const int n = std::snprintf(head, sizeof(head), "P5\n%d %d\n255\n", width, height);
    return writeAll(path, head, static_cast<size_t>(n), gray, err);
}

bool saveBmp24(const std::string& path, const std::vector<uint8_t>& bgr, int width, int height,
               std::string* err) {
    if (width <= 0 || height <= 0 ||
        bgr.size() < static_cast<size_t>(width) * static_cast<size_t>(height) * 3) {
        if (err) *err = "BGR 图尺寸非法";
        return false;
    }
    const int row_bytes = width * 3;
    const int padding = (4 - (row_bytes % 4)) % 4;
    const uint32_t image_size = static_cast<uint32_t>((row_bytes + padding) * height);
    const uint32_t file_size = 54 + image_size;

    uint8_t head[54] = {0};
    head[0] = 'B';
    head[1] = 'M';
    putLe32(&head[2], file_size);
    putLe32(&head[10], 54);
    putLe32(&head[14], 40);
    putLe32(&head[18], static_cast<uint32_t>(width));
    putLe32(&head[22], static_cast<uint32_t>(height));
    putLe16(&head[26], 1);
    putLe16(&head[28], 24);
    putLe32(&head[34], image_size);
    putLe32(&head[38], 2835);
    putLe32(&head[42], 2835);

    // BMP 自底向上存储
    std::vector<uint8_t> body;
    body.resize(static_cast<size_t>(image_size));
    for (int y = 0; y < height; ++y) {
        const uint8_t* src = &bgr[static_cast<size_t>(height - 1 - y) * row_bytes];
        std::memcpy(&body[static_cast<size_t>(y) * (row_bytes + padding)], src,
                    static_cast<size_t>(row_bytes));
    }
    return writeAll(path, head, sizeof(head), body, err);
}

bool saveFrame(const std::string& dir, const std::string& stem, const Frame& frame,
               std::string* out_path, std::string* err) {
    const bool color = (frame.pixel_format == GX_PIXEL_FORMAT_RGB8 ||
                        frame.pixel_format == GX_PIXEL_FORMAT_BGR8 ||
                        frame.pixel_format == GX_PIXEL_FORMAT_BAYER_RG8 ||
                        frame.pixel_format == GX_PIXEL_FORMAT_BAYER_GR8 ||
                        frame.pixel_format == GX_PIXEL_FORMAT_BAYER_GB8 ||
                        frame.pixel_format == GX_PIXEL_FORMAT_BAYER_BG8);

    const std::string path = dir + "/" + stem + (color ? ".bmp" : ".pgm");
    if (color) {
        std::vector<uint8_t> bgr;
        if (!toBgr24(frame, bgr, err)) return false;
        if (!saveBmp24(path, bgr, frame.width, frame.height, err)) return false;
    } else {
        std::vector<uint8_t> gray;
        if (!toGray8(frame, gray, err)) return false;
        if (!savePgm(path, gray, frame.width, frame.height, err)) return false;
    }
    if (out_path) *out_path = path;
    return true;
}

}  // namespace cam
