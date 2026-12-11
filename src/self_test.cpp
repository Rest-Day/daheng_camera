#include "self_test.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <vector>

#include "frame.h"
#include "GxPixelFormat.h"

namespace cam {
namespace {

bool fileExists(const std::string& p) {
    std::error_code ec;
    return std::filesystem::exists(p, ec);
}

bool bmpSizeOk(const std::string& p, int w, int h) {
    std::error_code ec;
    const auto size = std::filesystem::file_size(p, ec);
    if (ec) return false;
    const int row = w * 3;
    const int pad = (4 - (row % 4)) % 4;
    const size_t expect = 54 + static_cast<size_t>(row + pad) * h;
    return size == expect;
}

// 按 BayerRG 排列把 RGB 图降采样成 raw8
std::vector<uint8_t> toBayerRG(const std::vector<uint8_t>& rgb, int w, int h) {
    std::vector<uint8_t> raw(static_cast<size_t>(w) * h, 0);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const size_t i = (static_cast<size_t>(y) * w + x) * 3;
            const bool evenY = (y % 2 == 0), evenX = (x % 2 == 0);
            uint8_t v;
            if (evenY && evenX)      v = rgb[i + 0];  // R
            else if (!evenY && !evenX) v = rgb[i + 2];  // B
            else                       v = rgb[i + 1];  // G
            raw[static_cast<size_t>(y) * w + x] = v;
        }
    }
    return raw;
}

}  // namespace

int runSelfTest(const std::string& dump_dir) {
    int failures = 0;
    std::error_code ec;
    std::filesystem::create_directories(dump_dir, ec);
    std::printf("== 自检开始（合成帧，非真实相机）==\n");

    const int w = 640, h = 480;

    // --- 1) 彩色 Bayer 链路 ---
    std::vector<uint8_t> rgb(static_cast<size_t>(w) * h * 3, 0);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            uint8_t* p = &rgb[(static_cast<size_t>(y) * w + x) * 3];
            if (x < w / 3) {
                p[0] = 220; p[1] = 30; p[2] = 30;   // 红
            } else if (x < 2 * w / 3) {
                p[0] = 30; p[1] = 220; p[2] = 30;   // 绿
            } else {
                p[0] = 30; p[1] = 30; p[2] = 220;   // 蓝
            }
        }
    }

    Frame bayer;
    bayer.width = w;
    bayer.height = h;
    bayer.pixel_format = GX_PIXEL_FORMAT_BAYER_RG8;
    bayer.frame_id = 1;
    bayer.data = toBayerRG(rgb, w, h);

    std::vector<uint8_t> bgr;
    std::string err;
    if (!toBgr24(bayer, bgr, &err)) {
        std::printf("  [FAIL] Bayer->BGR: %s\n", err.c_str());
        ++failures;
    } else {
        auto at = [&](int x, int y, int c) {
            return static_cast<int>(bgr[(static_cast<size_t>(y) * w + x) * 3 + c]);
        };
        const int cx[3] = {w / 6, w / 2, 5 * w / 6};
        const int expect[3] = {0, 1, 2};  // 依次应为 R / G / B 主导
        for (int i = 0; i < 3; ++i) {
            const int b = at(cx[i], h / 2, 0), g = at(cx[i], h / 2, 1), r = at(cx[i], h / 2, 2);
            const int v[3] = {r, g, b};
            int best = 0;
            for (int k = 1; k < 3; ++k)
                if (v[k] > v[best]) best = k;
            const int strong = v[expect[i]];
            // 主导通道接近 220，其余两通道应回落到 30 附近（允许插值误差）
            const bool ok = (best == expect[i]) && strong > 150 &&
                            (v[(expect[i] + 1) % 3] < 60) && (v[(expect[i] + 2) % 3] < 60);
            std::printf("  [%s] Bayer 第%d块 中心色 R=%d G=%d B=%d（期望 %c 主导）\n",
                        ok ? " OK " : "FAIL", i + 1, r, g, b, "RGB"[expect[i]]);
            if (!ok) ++failures;
        }

        const std::string p = dump_dir + "/selftest_bayer";
        std::string out;
        if (!saveFrame(dump_dir, "selftest_bayer", bayer, &out, &err)) {
            std::printf("  [FAIL] Bayer 存图: %s\n", err.c_str());
            ++failures;
        } else if (!fileExists(out) || !bmpSizeOk(out, w, h)) {
            std::printf("  [FAIL] BMP 尺寸/大小异常: %s\n", out.c_str());
            ++failures;
        } else {
            std::printf("  [ OK ] 彩色帧落盘 %s\n", out.c_str());
        }
    }

    // --- 2) 灰度链路 ---
    Frame mono;
    mono.width = w;
    mono.height = h;
    mono.pixel_format = GX_PIXEL_FORMAT_MONO8;
    mono.frame_id = 2;
    mono.data.resize(static_cast<size_t>(w) * h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            mono.data[static_cast<size_t>(y) * w + x] = static_cast<uint8_t>(x * 255 / (w - 1));

    std::vector<uint8_t> gray;
    if (!toGray8(mono, gray, &err)) {
        std::printf("  [FAIL] Mono->gray: %s\n", err.c_str());
        ++failures;
    } else {
        const bool ramp_ok = gray.front() == 0 && gray[w - 1] == 255;
        std::printf("  [%s] 灰度渐变 左=%d 右=%d\n", ramp_ok ? " OK " : "FAIL", gray.front(),
                    gray[w - 1]);
        if (!ramp_ok) ++failures;
    }

    std::string out;
    if (!saveFrame(dump_dir, "selftest_mono", mono, &out, &err)) {
        std::printf("  [FAIL] 灰度存图: %s\n", err.c_str());
        ++failures;
    } else {
        std::printf("  [ OK ] 灰度帧落盘 %s\n", out.c_str());
    }

    // --- 3) 不支持格式应明确报错而不是崩溃 ---
    Frame odd;
    odd.width = 4;
    odd.height = 4;
    odd.pixel_format = GX_PIXEL_FORMAT_MONO16;
    odd.data.assign(32, 0);
    std::string odd_err;
    if (toGray8(odd, gray, &odd_err)) {
        std::printf("  [FAIL] 未支持格式居然转换成功\n");
        ++failures;
    } else {
        std::printf("  [ OK ] 未支持格式给出提示: %s\n", odd_err.c_str());
    }

    std::printf("== 自检结束：%s（失败 %d 项）==\n", failures == 0 ? "通过" : "未通过", failures);
    return failures;
}

}  // namespace cam
