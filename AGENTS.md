# AGENTS.md —— 给 AI 助手的项目说明

本文件面向在克隆后接手本仓库的 AI 助手。人类读者请先看 [README.md](README.md)。
内容说明「这个仓库是什么、环境是什么样、哪些地方不能凭直觉改」。事实以本文件为准，
与 README 冲突时以本文件为主（本文件更新更频繁）。

---

## 1. 项目定位

大恒（Daheng Imaging / Galaxy）工业相机的**连续采集**层，Windows + C++17 + GxIAPI（C 接口）。

- 已实现：设备枚举、打开、参数配置、连续采集线程、有界帧队列、像素格式转换、存图、统计。
- 未实现：OpenCV 处理与显示、录制、GUI、多相机调度、ROS2 节点。
- 本仓库**不包含** SDK：相机 SDK 由使用者本机安装，工程只引用其头文件/库/DLL。

设计原则：采集层与处理层解耦。`Frame` 是纯数据（无 OpenCV 类型），
后续接 OpenCV / ROS2 时应新增适配层，而不是把 `cv::Mat` 渗进 `gx_camera.*`。

## 2. 目录职责（改代码前先看这里）

| 路径 | 职责 | 改动注意 |
| --- | --- | --- |
| `src/main.cpp` | CLI 解析、主循环、统计打印、退出码 | 新增参数要同步 `printUsage()` 与 README 参数表 |
| `src/config.{h,cpp}` | YAML 解析、键→字段映射、`--print-config` | 键表是数据驱动的（`KeyTable`），加新键只增 `add({...}, setter)` |
| `config/camera.yaml` | 运行配置（相机/采集/输出三段） | 用户手改区；`camara.yaml` 只作为历史误拼的回退，不要往里加新键 |
| `src/gx_camera.{h,cpp}` | SDK 生命周期、参数配置、采集线程、队列、统计 | 唯一允许直接调用 `GX*` 接口的文件（`frame.cpp` 只用像素格式常量） |
| `src/frame.{h,cpp}` | `Frame` 容器、Bayer 插值、PGM/BMP 落盘 | 保持零第三方依赖，不要引入 OpenCV |
| `src/sdk_env.{h,cpp}` | SDK 环境探测与自举（GenTL/GenICam/PATH）、重启自身 | 见 §5「CRT 陷阱」，改这里容易把启动搞死 |
| `src/self_test.{h,cpp}` | 合成帧自检（无需相机） | 新增像素格式时同步加断言 |
| `scripts/prepare-sdk-headers.ps1` | 把 SDK 头转 UTF-8 并打 GCC 兼容补丁 | 补丁表是数据驱动的，加补丁只改 `$patches` |
| `scripts/build.ps1` | 一键构建 + 复制运行时 DLL | Windows 主构建路径 |
| `CMakeLists.txt` | CMake 构建（MinGW / VS / Ubuntu） | Linux 分支未在本机验证过 |
| `third_party/galaxy/inc/` | 上述脚本生成的 SDK 头副本 | **生成物，已 gitignore，不要手工编辑** |

## 3. 本机环境事实（2026-12 验证）

- 相机 SDK：`C:\Program Files\Daheng Imaging\GalaxySDK`（Galaxy SDK 2.6.2611.9241）。
  头文件在 `Development\VC SDK\inc`，导入库 `Development\VC SDK\lib\x64\GxIAPI.lib`，
  运行时 DLL 在 `APIDll\Win64` 与 `GenICam\bin\Win64_x64`，GenTL 生产者在 `GenTL\Win64`。
- 相机：**本机当前未接相机**（只有内置 UVC 摄像头）。`--list` 返回 `未枚举到相机`（退出码 1）属正常。
- 编译器：MSYS2 `C:\msys64\ucrt64\bin\g++.exe`（16.1.0，x86_64-w64-mingw32）。
  没有 MSVC / `cl` / vswhere，没有 vcpkg，没有 ninja，没有 OpenCV（Python 有 3.13 但无 `cv2`）。
- CMake：`C:\Program Files\CMake\bin\cmake.exe`（4.5.0-rc1）。
- Shell：**没有 `pwsh`**，用 `powershell.exe`（5.1）。`.ps1` 必须存成 **UTF-8 with BOM**，
  否则 5.1 按 GBK 解码中文注释会报 `UnexpectedToken`（踩过）。用 `edit` 工具改过 `.ps1` 后要补 BOM。

## 4. 构建与验证（改完必跑）

```powershell
powershell -ExecutionPolicy Bypass -File scripts\build.ps1          # 生成头文件 + 编译 + 复制 DLL
powershell -ExecutionPolicy Bypass -File scripts\build.ps1 -Clean   # 全量重来
.\build\camera_collect.exe --self-test                              # 无相机自检，期望「通过（失败 0 项）」
.\build\camera_collect.exe --list                                    # 无相机时期望「未枚举到相机」，退出码 1
```

CMake 路线（本机可行，注意别带 `-j`：`mingw32-make` 会报 `invalid output sync mutex`）：

```powershell
cmake -S . -B build/cmake -G "MinGW Makefiles" `
  -DCMAKE_CXX_COMPILER=C:/msys64/ucrt64/bin/g++.exe `
  -DCMAKE_MAKE_PROGRAM=C:/msys64/ucrt64/bin/mingw32-make.exe `
  "-DGALAXY_SDK_ROOT=C:/Program Files/Daheng Imaging/GalaxySDK"
cmake --build build/cmake
```

判定标准：编译零警告；`--self-test` 全绿；有相机时 `--frames 100 --dump-every 20` 能出图且 fps 稳定。
没有相机时**不要假装验证过采集**，只报告到枚举这一层。

## 5. 已知陷阱（都不要重新踩）

1. **SDK 头文件不能直接喂 GCC**：`GXDef.h` 是 GBK，且含 `enum GX_AUTO_CONNECTION_STATUS_ENTRY;`
   这类 MSVC 才接受的枚举前置声明（GCC 报 `use of enum ... without previous declaration`），
   另有 `typedef enum ...;` 无别名写法告警。必须走 `prepare-sdk-headers.ps1` 生成补丁副本，
   `CMakeLists.txt` / `build.ps1` 都已指向该副本。
2. **GxIAPI 的旧版 CRT 读不到进程内改的环境变量**：`SetEnvironmentVariable` 后再 `GXInitLib` 会失败并报
   `{Failed to get GenTL path}`。正确做法是补齐环境后**重启自身**（`sdk_env.cpp` 的 `relaunchSelf`，
   用 `CAMERA_SDK_ENV_READY` 标记防递归）。别把它简化成一次 `SetEnvironmentVariable` 就算完。
3. **DLL 不随仓库分发**：链接成功但启动即 `0xC0000135`（STATUS_DLL_NOT_FOUND）说明缺 `GxIAPI.dll`
   或 GenICam 依赖。`build.ps1` 与 CMake POST_BUILD 会把两个目录的 DLL 复制到输出目录；手工构建时别忘。
4. **Bayer 通道取错**：R/B 像素的缺失通道落在 2×2 **对角**，只用 4 邻域会退化成取自身值（颜色串色）。
   `frame.cpp` 的 `sampleChannel` 先 4 邻域再对角邻域，改动前先跑 `--self-test`。
5. **回调/取帧线程里不做重活**：`GXDQBuf` 拿的是相机内部 buffer，拷贝后必须立刻 `GXQBuf`。
   在这条路径上加 `imshow`、写盘、日志刷屏都会拉低帧率甚至丢帧。
6. **MSVC `.lib` 用 MinGW 链接**：本机实测 `g++.exe ... GxIAPI.lib` 可直接链接成功，不需要 `gendef`/`dlltool`。
   若换环境失败，再用 `gendef GxIAPI.dll` + `dlltool` 生成导入库。
7. **`third_party/galaxy/inc` 与 `build/` 是生成物**：前者被 `.gitignore` 忽略，
   克隆后第一次构建必须先生成；后者含几十 MB DLL，同样不入库。

## 6. 代码约定

- 语言：注释与用户可见文案用中文；标识符英文；错误信息带具体动作（`"设置 Width 失败，status=…"`）。
- 错误处理：返回 `bool` + `std::string* err`，不抛异常（SDK 是 C 接口，异常只会泄漏句柄）。
- 资源：`GxCamera` 构造/析构成对，`close()` 幂等；禁止裸 `GXOpenDevice` 不配对 `GXCloseDevice`。
- 线程：只有 `captureLoop()` 一条采集线程；共享状态一律加锁（`mu_` / `stat_mu_` / `err_mu_`），
  停止顺序必须是 `running_=false` → `join` → `AcquisitionStop`。
- 队列：容量默认 4，满则丢最旧并发通知，`dropped` 计数。要改策略先说明理由，不要改成阻塞相机。
- 退出码：`0` 正常 / `1` 枚举为空（`--list`）/ `2` 参数错 / `3` 库初始化失败 / `4` 无设备 / `5` 打开失败 / `6` 开始采集失败。

## 7. 配置文件（yaml → 代码 → 设备节点）

优先级：**命令行 > `config/camera.yaml` > `CameraConfig` 字段初值**。
解析在 `src/config.cpp`，键表是 `KeyTable` 的 `setters`；每个 setter 直接写 `AppConfig` 字段。

| yaml 键（含别名） | 结构体字段 | 最终落点 |
| --- | --- | --- |
| `camera.serial` / `sn` | `CameraConfig::serial` | `GX_OPEN_PARAM{openMode=GX_OPEN_SN}` |
| `camera.index` | `CameraConfig::index` | 枚举序选设备（serial 为空时） |
| `camera.pixel_format` / `pixelformat` | `CameraConfig::pixel_format` | 设备节点 `PixelFormat`（必需项） |
| `camera.width` / `height` | `CameraConfig::width/height` | 节点 `Width`/`Height`，先清 `OffsetX/Y` |
| `camera.exposure_us` / `exposure` | `CameraConfig::exposure_us` | `ExposureAuto=Off` → `ExposureTime` |
| `camera.gain_db` / `gain` | `CameraConfig::gain_db` | `GainAuto=Off` → `Gain` |
| `camera.gamma` | `CameraConfig::gamma` | 节点 `Gamma`（可选节点，失败不致命） |
| `camera.offset_x` / `offset_y` | `CameraConfig::offset_x/offset_y` | 节点 `OffsetX`/`OffsetY`；`<0` = 设 ROI 前归零 |
| `camera.frame_rate_enable` | `CameraConfig::frame_rate_enable` | 节点 `AcquisitionFrameRateEnable`（bool） |
| `camera.frame_rate` / `fps` | `CameraConfig::frame_rate` | 节点 `AcquisitionFrameRate`；**必须先 enable，且在曝光之后设** |
| `camera.trigger` / `trigger_mode` | `CameraConfig::software_trigger` | `TriggerMode` + `TriggerSource` |
| `camera.buffer_count` / `buffers` | `CameraConfig::buffer_count` | `GXSetAcqusitionBufferNumber` |
| `capture.ring_capacity` / `queue_size` | `CameraConfig::ring_capacity` | `captureLoop()` 的队列容量 |
| `capture.dq_timeout_ms` / `timeout_ms` | `CameraConfig::dq_timeout_ms` | `GXDQBuf` 超时 |
| `capture.frames` / `count` | `AppConfig::frames` | 主循环退出条件 |
| `capture.seconds` / `duration` | `AppConfig::seconds` | 主循环退出条件 |
| `output.dump_dir` / `dir` | `AppConfig::dump_dir` | `saveFrame()` |
| `output.dump_every` / `every` | `AppConfig::dump_every` | 每 N 帧存图 |

行为约定：

- 未知键**不中断**，进 `ConfigLoadInfo::warnings` 并给编辑距离最近的建议（例：`ring_capcacity` → `ring_capacity`）。
- 取值非法（如 `trigger: abc`）→ 打印带行号的错误，退出码 `2`。
- `trigger` 对 `contin*` 前缀做兼容并警告，其余取值走 `continuous/software/on/off` 白名单。
- 文件不存在不算错误，直接走默认值；`defaultConfigPath()` 先找 `camera.yaml` 再找 `camara.yaml`。
- 新增配置项：`add({"camera.new_key"}, setter)` 一行，并在 `printConfig()` 与 README 表里补上。

验证：`.\build\camera_collect.exe --print-config` 打印合并结果与警告。

## 8. 扩展指引
- **加像素格式**：`frame.cpp` 的 `pixelFormatName` / `toGray8` / `toBgr24` 三处同步；`self_test.cpp` 加断言。
  Mono10/12 这类高位深需要移位到 8bit，注意 `DxValidBit` 规则，别直接截断。
- **接 OpenCV**：新增 `src/frame_cv.{h,cpp}` 把 `Frame` 包成 `cv::Mat`（Mono8 → `CV_8UC1` 引用，
  彩色走 `toBgr24` → `CV_8UC3`）；CMake 里加可选 `find_package(OpenCV QUIET)` 与独立可执行目标，
  不要改 `gx_camera.*` 的接口。
- **上 Ubuntu 22.04**：`CMakeLists.txt` 的 `else()` 分支已留位（`gxiapi` + Threads），
  需补 udev 规则与非 root 权限说明；`sdk_env.cpp` 的 Linux 分支只做了 `GALAXY_SDK_ROOT` 探测，未实测。
- **多相机**：`GxCamera` 目前单设备单流。多机需按 SN 建多实例并把队列/统计做成 per-instance，
  `GXInitLib` 仍是进程级单例（已用引用计数处理）。

## 9. 不要做的事

- 不要手工修改 `third_party/galaxy/inc/` 下的头文件（会被脚本覆盖）。
- 不要为了「能编译」而把 `GxIAPI` 换成 C++ SDK（`GxIAPICPP`）——组长要求的是 C SDK，且仓库内只链接了 `GxIAPI.lib`。
- 不要在无相机环境下声称采集链路已验证；能验证的只有编译、`--self-test`、枚举到 0 台。
- 不要提交 `build/`、`captures/`、`.sdkref/`、`third_party/galaxy/inc/`。
- 不要用 `git commit` / `git push`，除非用户明确要求。
