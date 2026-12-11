// 无相机时的自检：用合成帧验证「帧容器 / 像素格式转换 / 落盘」三段链路。
// 只验证下游逻辑，不替代真实相机联调。
#pragma once

#include <string>

namespace cam {

// 返回 0 表示通过；非 0 为失败项数。
int runSelfTest(const std::string& dump_dir);

}  // namespace cam
