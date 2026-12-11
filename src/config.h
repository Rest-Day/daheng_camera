// YAML 配置加载：把 config/camera.yaml 映射到 CameraConfig 与运行期选项。
// 刻意不引第三方库：只需要两层缩进的 key: value，手写解析即可。
#pragma once

#include <string>
#include <vector>

#include "gx_camera.h"

namespace cam {

// 一台相机的完整运行配置 = 相机参数 + 采集循环 + 输出
struct AppConfig {
    CameraConfig camera;
    long long frames = 0;          // 采够多少帧退出（0 = 不限）
    double seconds = 0.0;          // 采够多少秒退出（0 = 不限）
    int dump_every = 0;            // 每 N 帧存一张（0 = 不存）
    std::string dump_dir = "captures";
};

struct ConfigLoadInfo {
    std::string path;                   // 实际读取的文件
    std::vector<std::string> warnings;  // 未知键（含拼写建议）、被纠正的取值
};

// 默认配置路径：优先 ./config/camera.yaml，其次 ./config/camara.yaml（兼容误拼）
std::string defaultConfigPath();

// 读取并映射；文件不存在返回 false 且 err 为空（便于“没有配置也能跑”）。
// 语法/取值错误返回 false 并写 err；未知键只记 warning，不中断。
bool loadConfigFile(const std::string& path, AppConfig* out, ConfigLoadInfo* info, std::string* err);

// 打印生效配置（--print-config）
void printConfig(const AppConfig& cfg, const ConfigLoadInfo* info);

}  // namespace cam
