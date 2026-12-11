// camera_collect —— 大恒 Galaxy 相机连续采集入口。
// 配置优先级：命令行参数 > config/camera.yaml > 内置默认值。
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <string>

#include "config.h"
#include "frame.h"
#include "gx_camera.h"
#include "sdk_env.h"
#include "self_test.h"

#ifdef _WIN32
#include <windows.h>
#endif

namespace {

std::atomic<bool> g_stop{false};

void onSigint(int) { g_stop = true; }

#ifdef _WIN32
BOOL WINAPI consoleHandler(DWORD type) {
    if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT || type == CTRL_CLOSE_EVENT) {
        g_stop = true;
        return TRUE;
    }
    return FALSE;
}
#endif

void installSignalHandlers() {
    std::signal(SIGINT, onSigint);
    std::signal(SIGTERM, onSigint);
#ifdef _WIN32
    SetConsoleCtrlHandler(consoleHandler, TRUE);
#endif
}

void printUsage() {
    std::cout <<
        R"(camera_collect —— 大恒 Galaxy (GxIAPI) 相机连续采集

用法:
  camera_collect --list
  camera_collect [选项]

配置文件:
  默认读取 config/camera.yaml（不存在则用内置默认值）。
  命令行参数优先于配置文件；配置文件里的键见 AGENTS.md 或 README。

选项:
  --config <path>        指定配置文件（默认 config/camera.yaml）
  --print-config         打印合并后的生效配置后退出
  --list                 只枚举相机，不采集
  --self-test            用合成帧自检（转换/落盘，不需要相机）
  --sn <serial>          按序列号打开（默认第一台）
  --index <n>            按序号打开（0 起）
  --pixel-format <name>  Mono8 / BayerRG8 / BayerGB8 / RGB8 ...（默认不改动设备当前值）
  --width <n> --height <n>   设置 ROI（默认不改动）
  --exposure <us>        曝光时间，微秒（默认不改动，自动曝光保持设备设置）
  --gain <db>            增益 dB（默认不改动）
  --gamma <v>            Gamma（默认不改动，1.0 = 线性）
  --fps <n>              开启固定帧率并设为 n fps（默认不使能）
  --trigger              软触发模式（默认连续采集）
  --frames <n>           采到 n 帧后退出（默认 0 = 一直采到 Ctrl+C）
  --seconds <f>          采够多少秒后退出
  --dump-every <n>       每 n 帧存一张图（默认 0 = 不存）
  --dump-dir <dir>       存图目录（默认 ./captures）
  --help                 显示本帮助

示例:
  camera_collect --print-config
  camera_collect --list
  camera_collect --config config/camera.yaml --frames 300 --dump-every 30
  camera_collect --pixel-format Mono8 --exposure 8000
)";
}

struct Args {
    bool list_only = false;
    bool self_test = false;
    bool print_config = false;
    std::string config_path;         // 实际使用的配置文件
    cam::AppConfig app;              // 合并后的生效配置
    cam::ConfigLoadInfo cfg_info;    // 来源与警告
};

// 预扫描 --config（正式解析之前就要知道去哪读文件）
std::string scanConfigPath(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        const std::string k = argv[i];
        if (k == "--config" && i + 1 < argc) return argv[i + 1];
        if (k.rfind("--config=", 0) == 0) return k.substr(std::strlen("--config="));
    }
    return {};
}

bool parseArgs(int argc, char** argv, Args* a, std::string* err) {
    for (int i = 1; i < argc; ++i) {
        const std::string k = argv[i];
        auto need = [&](const char* name) -> const char* {
            if (i + 1 >= argc) {
                *err = std::string("参数 ") + name + " 缺少取值";
                return nullptr;
            }
            return argv[++i];
        };

        if (k == "--list") {
            a->list_only = true;
        } else if (k == "--self-test") {
            a->self_test = true;
        } else if (k == "--print-config") {
            a->print_config = true;
        } else if (k == "--config" || k.rfind("--config=", 0) == 0) {
            if (k == "--config" && !need("--config")) return false;  // 已预扫描，这里只校验
        } else if (k == "--help" || k == "-h") {
            printUsage();
            std::exit(0);
        } else if (k == "--sn") {
            const char* v = need("--sn");
            if (!v) return false;
            a->app.camera.serial = v;
        } else if (k == "--index") {
            const char* v = need("--index");
            if (!v) return false;
            a->app.camera.index = std::atoi(v);
        } else if (k == "--pixel-format") {
            const char* v = need("--pixel-format");
            if (!v) return false;
            a->app.camera.pixel_format = v;
        } else if (k == "--width") {
            const char* v = need("--width");
            if (!v) return false;
            a->app.camera.width = std::atoi(v);
        } else if (k == "--height") {
            const char* v = need("--height");
            if (!v) return false;
            a->app.camera.height = std::atoi(v);
        } else if (k == "--exposure") {
            const char* v = need("--exposure");
            if (!v) return false;
            a->app.camera.exposure_us = std::atof(v);
        } else if (k == "--gain") {
            const char* v = need("--gain");
            if (!v) return false;
            a->app.camera.gain_db = std::atof(v);
        } else if (k == "--gamma") {
            const char* v = need("--gamma");
            if (!v) return false;
            a->app.camera.gamma = std::atof(v);
        } else if (k == "--fps") {
            const char* v = need("--fps");
            if (!v) return false;
            a->app.camera.frame_rate_enable = true;
            a->app.camera.frame_rate = std::atof(v);
        } else if (k == "--trigger") {
            a->app.camera.software_trigger = true;
        } else if (k == "--frames") {
            const char* v = need("--frames");
            if (!v) return false;
            a->app.frames = std::atoll(v);
        } else if (k == "--seconds") {
            const char* v = need("--seconds");
            if (!v) return false;
            a->app.seconds = std::atof(v);
        } else if (k == "--dump-every") {
            const char* v = need("--dump-every");
            if (!v) return false;
            a->app.dump_every = std::atoi(v);
        } else if (k == "--dump-dir") {
            const char* v = need("--dump-dir");
            if (!v) return false;
            a->app.dump_dir = v;
        } else {
            *err = "未知参数: " + k + "（--help 看用法）";
            return false;
        }
    }
    return true;
}

void printDevices(const std::vector<cam::DeviceInfo>& devs) {
    if (devs.empty()) {
        std::printf("未枚举到相机。\n");
        return;
    }
    std::printf("枚举到 %zu 台相机：\n", devs.size());
    for (size_t i = 0; i < devs.size(); ++i) {
        std::printf("  [%zu] SN=%-16s 型号=%-24s 接口=%-6s 厂商=%s\n", i, devs[i].serial.c_str(),
                    devs[i].model.c_str(), cam::deviceClassName(devs[i].device_class),
                    devs[i].vendor.c_str());
    }
}

}  // namespace

int main(int argc, char** argv) {
    // --help 放在配置加载之前：配置写坏了也要能看到用法
    for (int i = 1; i < argc; ++i) {
        const std::string k = argv[i];
        if (k == "--help" || k == "-h") {
            printUsage();
            return 0;
        }
    }

    Args args;
    std::string err;

    // 1) 配置文件：--config 指定 > 默认 config/camera.yaml
    args.config_path = scanConfigPath(argc, argv);
    if (args.config_path.empty()) args.config_path = cam::defaultConfigPath();

    if (!cam::loadConfigFile(args.config_path, &args.app, &args.cfg_info, &err)) {
        if (!err.empty()) {
            std::fprintf(stderr, "[配置错误] %s\n", err.c_str());
            return 2;
        }
        // 文件不存在：走内置默认值，静默
        args.cfg_info.path.clear();
    }
    for (const auto& w : args.cfg_info.warnings) std::fprintf(stderr, "[配置警告] %s\n", w.c_str());

    // 2) 命令行覆盖配置文件
    if (!parseArgs(argc, argv, &args, &err)) {
        std::fprintf(stderr, "%s\n", err.c_str());
        return 2;
    }

    if (args.print_config) {
        cam::printConfig(args.app, &args.cfg_info);
        return 0;
    }

    if (args.self_test) {
        std::printf("自检使用输出目录: %s\n", args.app.dump_dir.c_str());
        return cam::runSelfTest(args.app.dump_dir) == 0 ? 0 : 1;
    }

    // GxIAPI 用旧版 CRT，进程起来后再改环境变量它读不到，只能带着补齐的环境重启自身。
    const std::string sdk_root = cam::prepareSdkEnvironment(&err);
    if (sdk_root.empty()) {
        std::fprintf(stderr, "[错误] %s\n", err.c_str());
        return 3;
    }
    if (cam::sdkEnvNeedsRestart()) {
        const int code = cam::relaunchSelf(&err);
        if (code >= 0) return code;
        std::fprintf(stderr, "[警告] %s（继续以当前环境尝试）\n", err.c_str());
    }

    if (!cam::GxCamera::libInit(&err)) {
        std::fprintf(stderr, "[错误] %s\n", err.c_str());
        return 3;
    }

    auto devs = cam::GxCamera::enumerate(&err);
    if (args.list_only) {
        printDevices(devs);
        cam::GxCamera::libUninit();
        return devs.empty() ? 1 : 0;
    }

    if (devs.empty()) {
        std::fprintf(stderr, "[错误] 未枚举到相机：%s\n", err.empty() ? "设备数为 0" : err.c_str());
        std::fprintf(stderr, "        检查：相机供电、USB3 是否直连、网口相机 IP 是否同网段。\n");
        cam::GxCamera::libUninit();
        return 4;
    }

    installSignalHandlers();

    const cam::CameraConfig& ccfg = args.app.camera;
    std::printf("配置: %s\n", args.cfg_info.path.empty() ? "(内置默认值)" : args.cfg_info.path.c_str());

    cam::GxCamera cam;
    if (!cam.open(ccfg, &err)) {
        std::fprintf(stderr, "[错误] 打开相机失败：%s\n", err.c_str());
        cam::GxCamera::libUninit();
        return 5;
    }
    std::printf("已打开相机 SN=%s\n", cam.serial().c_str());

    if (!cam.start(&err)) {
        std::fprintf(stderr, "[错误] 开始采集失败：%s\n", err.c_str());
        cam.close();
        cam::GxCamera::libUninit();
        return 6;
    }
    std::printf("开始连续采集（Ctrl+C 停止）\n");

    const auto t_start = std::chrono::steady_clock::now();
    long long got = 0;
    long long dumped = 0;
    int64_t last_report_ms = 0;

    while (!g_stop.load()) {
        cam::Frame frame;
        if (!cam.getFrame(frame, 500)) {
            const auto st = cam.stats();
            if (st.timeouts > 0 && st.timeouts % 5 == 0) {
                std::printf("[等待] 尚未收到帧（超时 %llu 次，错误 %llu 次）\n",
                            static_cast<unsigned long long>(st.timeouts),
                            static_cast<unsigned long long>(st.errors));
            }
            if (args.app.seconds > 0.0) {
                const double elapsed =
                    std::chrono::duration<double>(std::chrono::steady_clock::now() - t_start).count();
                if (elapsed >= args.app.seconds) break;
            }
            continue;
        }

        ++got;

        if (args.app.dump_every > 0 && (got % args.app.dump_every) == 0) {
            std::error_code ec;
            std::filesystem::create_directories(args.app.dump_dir, ec);
            char stem[64];
            std::snprintf(stem, sizeof(stem), "frame_%08lld", got);
            std::string out_path;
            std::string dump_err;
            if (cam::saveFrame(args.app.dump_dir, stem, frame, &out_path, &dump_err)) {
                ++dumped;
                std::printf("  [存图] %s (%dx%d %s)\n", out_path.c_str(), frame.width, frame.height,
                            cam::pixelFormatName(frame.pixel_format));
            } else {
                std::fprintf(stderr, "  [存图失败] %s\n", dump_err.c_str());
            }
        }

        // 每秒打印一次实时状态
        const auto now = std::chrono::steady_clock::now();
        const int64_t now_ms =
            std::chrono::duration_cast<std::chrono::milliseconds>(now - t_start).count();
        if (now_ms - last_report_ms >= 1000) {
            last_report_ms = now_ms;
            const auto st = cam.stats();
            std::printf("[%6.2fs] 帧=%lld  fps=%.1f  丢=%llu  超时=%llu  错误=%llu  %dx%d %s\n",
                        now_ms / 1000.0, got, st.fps,
                        static_cast<unsigned long long>(st.dropped),
                        static_cast<unsigned long long>(st.timeouts),
                        static_cast<unsigned long long>(st.errors), frame.width, frame.height,
                        cam::pixelFormatName(frame.pixel_format));
            std::fflush(stdout);
        }

        if (args.app.frames > 0 && got >= args.app.frames) break;
        if (args.app.seconds > 0.0) {
            const double elapsed =
                std::chrono::duration<double>(std::chrono::steady_clock::now() - t_start).count();
            if (elapsed >= args.app.seconds) break;
        }
    }

    cam.stop();
    const auto st = cam.stats();
    const double elapsed =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - t_start).count();
    cam.close();
    cam::GxCamera::libUninit();

    std::printf("\n==== 采集结束 ====\n");
    std::printf("时长        : %.2f s\n", elapsed);
    std::printf("收到帧      : %lld\n", got);
    std::printf("平均帧率    : %.2f fps\n", elapsed > 0.0 ? got / elapsed : 0.0);
    std::printf("丢帧/超时   : %llu / %llu\n", static_cast<unsigned long long>(st.dropped),
                static_cast<unsigned long long>(st.timeouts));
    std::printf("异常帧      : %llu\n", static_cast<unsigned long long>(st.errors));
    std::printf("存储图片    : %lld 张（%s）\n", dumped, args.app.dump_dir.c_str());
    if (!st.frames && !got) std::printf("提示        : 一帧都没拿到，先确认镜头盖/曝光/触发模式。\n");
    return 0;
}
