# camera —— 大恒工业相机连续采集

感知组本周任务的第 1 步：在 Windows 上用大恒 Galaxy SDK（GxIAPI，C 接口）把相机连续采集跑起来。
本仓库当前只做**采集**这一层，图像处理（OpenCV）在后续步骤接在输出帧上，两边解耦。

> 接手本仓库的 AI 助手请先读 [AGENTS.md](AGENTS.md)：里面有环境事实、构建验证命令、已知陷阱与改动边界。

## 现状

- 连续采集：`GXDQBuf` 取帧（零拷贝）→ 拷贝到自有 `Frame` → 有界队列 → 调用方取帧
- 采集线程独立于显示/处理线程，队列满时丢最旧帧并计数（不阻塞相机）
- 支持 Mono8 / BayerRG8 / BayerGR8 / BayerGB8 / BayerBG8 / RGB8 / BGR8
- 落盘：灰度 `PGM`、彩色 `BMP`（不依赖 OpenCV，任何机器都能存图验证）
- 统计：实测 fps、丢帧、DQBuf 超时、异常帧
- 无相机时可用 `--self-test` 验证转换与落盘链路

## 目录

```
src/frame.{h,cpp}       帧容器、像素格式转换（Bayer 插值）、PGM/BMP 落盘
src/gx_camera.{h,cpp}   相机枚举/打开/参数配置/采集线程/队列/统计
src/sdk_env.{h,cpp}     SDK 运行环境自举（GenTL 路径、GenICam、PATH）
src/self_test.{h,cpp}   合成帧自检
src/main.cpp            命令行入口
scripts/prepare-sdk-headers.ps1   SDK 头文件 GBK→UTF-8 + GCC 兼容补丁
scripts/build.ps1       一键构建（MinGW g++）
CMakeLists.txt          CMake 构建（VS / MinGW / Ubuntu）
```

## 环境要求

| 项 | 要求 |
| --- | --- |
| 相机 SDK | 大恒 Galaxy SDK（本项目验证于 2.6.2611.9241），默认装在 `C:\Program Files\Daheng Imaging\GalaxySDK` |
| 编译器 | MSYS2 g++（`C:\msys64\ucrt64\bin\g++.exe`）或 Visual Studio 2019+ |
| 构建 | `scripts\build.ps1`，或 CMake 3.16+ |

## 构建

```powershell
# 一键（推荐，Windows PowerShell 5.1 即可）
powershell -ExecutionPolicy Bypass -File scripts\build.ps1

# 或 CMake
cmake -S . -B build -G "MinGW Makefiles" -DGALAXY_SDK_ROOT="C:/Program Files/Daheng Imaging/GalaxySDK"
cmake --build build
```

`build.ps1` 会做三件事：生成 UTF-8 兼容头文件副本 → 编译 → 把 `GxIAPI.dll` 与 GenICam 依赖复制到输出目录。

## 运行

```powershell
.\build\camera_collect.exe --list            # 枚举相机
.\build\camera_collect.exe --self-test       # 无相机自检
.\build\camera_collect.exe --frames 300 --dump-every 30 --dump-dir captures
```

参数：

| 参数 | 说明 |
| --- | --- |
| `--config <path>` | 指定配置文件（默认 `config/camera.yaml`） |
| `--print-config` | 打印合并后的生效配置后退出，不发命令给相机 |
| `--list` | 只枚举，不打开 |
| `--sn <SN>` / `--index <n>` | 选择相机（默认第 0 台） |
| `--pixel-format <name>` | `Mono8` / `BayerRG8` / `RGB8` …（默认沿用设备设置） |
| `--width/--height` | 设置 ROI（默认沿用） |
| `--exposure <us>` / `--gain <db>` | 曝光（微秒）/ 增益（dB） |
| `--trigger` | 软触发模式（默认连续采集） |
| `--frames <n>` / `--seconds <t>` | 采够多少帧/秒后退出 |
| `--dump-every <n>` / `--dump-dir <dir>` | 每 n 帧存一张图到目录 |
| `--self-test` | 合成帧自检 |

## 配置文件

`config/camera.yaml`。优先级：**命令行参数 > 配置文件 > 内置默认值**。
`--print-config` 可直接查看合并结果；文件里的拼写错误会给出建议（例如 `ring_capcacity` → `ring_capacity`）。

| yaml 键 | 程序字段 | 最终落点 |
| --- | --- | --- |
| `camera.serial` | `CameraConfig::serial` | `GX_OPEN_PARAM{openMode=GX_OPEN_SN}` |
| `camera.index` | `CameraConfig::index` | `serial` 为空时按枚举序号选设备 |
| `camera.pixel_format` | `CameraConfig::pixel_format` | 设备节点 `PixelFormat` |
| `camera.width` / `height` | `CameraConfig::width/height` | 设备节点 `Width` / `Height`（先清 `OffsetX/Y`） |
| `camera.exposure_us` | `CameraConfig::exposure_us` | `ExposureAuto=Off` → `ExposureTime`（μs） |
| `camera.gain_db` | `CameraConfig::gain_db` | `GainAuto=Off` → `Gain`（dB） |
| `camera.gamma` | `CameraConfig::gamma` | 节点 `Gamma`（可选） |
| `camera.offset_x` / `offset_y` | `CameraConfig::offset_x/offset_y` | 节点 `OffsetX` / `OffsetY`（`<0` = 设 ROI 时归零） |
| `camera.frame_rate_enable` | `CameraConfig::frame_rate_enable` | 节点 `AcquisitionFrameRateEnable` |
| `camera.frame_rate` | `CameraConfig::frame_rate` | 节点 `AcquisitionFrameRate`（fps，必须先把 enable 置 true） |
| `camera.trigger` | `CameraConfig::software_trigger` | `TriggerMode` + `TriggerSource=Software` |
| `camera.buffer_count` | `CameraConfig::buffer_count` | `GXSetAcqusitionBufferNumber` |
| `capture.ring_capacity` | `CameraConfig::ring_capacity` | 采集线程内部队列（满丢最旧） |
| `capture.dq_timeout_ms` | `CameraConfig::dq_timeout_ms` | `GXDQBuf` 超时参数 |
| `capture.frames` / `seconds` | `AppConfig::frames/seconds` | 主循环退出条件 |
| `output.dump_dir` / `dump_every` | `AppConfig::dump_dir/dump_every` | `saveFrame` 调用 |

别名（写哪个都认）：`sn`、`pixelformat`、`exposure`、`gain`、`trigger_mode`、`buffers`、`queue_size`、`timeout_ms`、`count`、`duration`、`dir`、`every`。

## 实现要点

1. **零拷贝 + 及时归还**：`GXDQBuf` 拿到的是相机内部 buffer，拷进 `Frame` 后立刻 `GXQBuf` 归还；
   不在回调/取帧线程里做显示或磁盘 IO，否则会拖垮采集。
2. **有界队列**：默认 4 帧，满了丢最旧帧并累计 `dropped`。实时性优先，宁可丢帧不阻塞。
3. **SDK 环境自举**：`GxIAPI.dll` 用旧版 CRT，进程起来后再 `SetEnvironmentVariable` 它读不到
   （会报 `Failed to get GenTL path`）。所以程序先探测 SDK 根目录，补齐
   `GENICAM_GENTL64_PATH` / `GALAXY_GENICAM_ROOT` / `PATH` 后**重启自身**再初始化库。
4. **头文件兼容**：SDK 头是 GBK 且含 MSVC 扩展写法（枚举前置声明），GCC 无法直接编译；
   `prepare-sdk-headers.ps1` 转码并打两处最小补丁，生成到 `third_party/galaxy/inc`（不入库）。
5. **Bayer 转换**：R/B 位置的缺失通道位于 2×2 对角，只用 4 邻域会取到自身值（颜色发错），
   因此先 4 邻域、取不到再退对角邻域。

## 常见问题

| 现象 | 处理 |
| --- | --- |
| `未枚举到相机` | 相机供电；USB3 直连主板（别接 hub）；GigE 相机与本机同网段、网卡开启巨帧（MTU 9014） |
| `GXInitLib 失败 … Failed to get GenTL path` | 说明环境自举失败：确认 SDK 装在默认路径，或设 `GALAXY_SDK_ROOT` |
| `暂不支持的像素格式` | 用 `--pixel-format Mono8`（或对应 `BayerXX8`）显式指定 |
| 有 fps 但存图全黑 | 曝光过短 / 镜头盖；先 `--exposure 20000` 试，并用 `--dump-every 30` 看 PGM |
| 一切正常但画面不连续 | 检查 `--trigger` 是否误开软触发 |

## 下一步

- 接 OpenCV：在 `getFrame` 返回的 `Frame` 上做 `cv::Mat` 包装（Mono8 → `CV_8UC1`，`toBgr24` → `CV_8UC3`）
- 显示/录制：`cv::imshow` 或 `cv::VideoWriter`
- Ubuntu 22.04：同一份源码换 `CMakeLists` 目标（`libgxiapi.so` + udev 规则），采集逻辑不必重写
