// 大恒 Galaxy SDK 的运行环境准备。
// GxIAPI 依赖 GenTL 生产者路径（GENICAM_GENTL64_PATH）与 GenICam 根目录；
// 这些通常由安装程序写进系统环境变量。GxIAPI 内部使用的是旧版 CRT，
// 进程启动后再改环境变量对它不生效，因此只能在启动前补齐 —— 需要时重跑自身。
#pragma once

#include <string>

namespace cam {

// 探测 SDK 根目录并补写环境变量；返回 SDK 根目录，失败返回空串。
std::string prepareSdkEnvironment(std::string* err);

// 环境是否是本次才补上的（需要以新环境重启进程才能被旧 CRT 看到）。
bool sdkEnvNeedsRestart();

// 用当前（已补齐的）环境重启自身，返回子进程退出码；失败返回 -1。
int relaunchSelf(std::string* err);

}  // namespace cam
