#include "sdk_env.h"

#include <cstdlib>
#include <filesystem>
#include <iterator>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

namespace cam {
namespace {

bool g_env_injected = false;  // 本次运行才开始补环境

std::string readEnv(const char* name) {
#ifdef _WIN32
    char buf[8192] = {0};
    const DWORD n = GetEnvironmentVariableA(name, buf, static_cast<DWORD>(sizeof(buf)));
    if (n == 0 || n >= sizeof(buf)) return std::string();
    return std::string(buf);
#else
    const char* v = std::getenv(name);
    return v ? std::string(v) : std::string();
#endif
}

bool writeEnv(const char* name, const std::string& value) {
#ifdef _WIN32
    return SetEnvironmentVariableA(name, value.empty() ? nullptr : value.c_str()) != 0;
#else
    return setenv(name, value.c_str(), 1) == 0;
#endif
}

std::string sdkSeparator() { return std::filesystem::path::preferred_separator == '\\' ? "\\" : "/"; }

bool looksLikeSdkRoot(const std::string& root) {
    namespace fs = std::filesystem;
    if (root.empty()) return false;
    std::error_code ec;
    const fs::path r(root);
#ifdef _WIN32
    const fs::path gentl = r / "GenTL" / "Win64";
#else
    const fs::path gentl = r / "GenTL";
#endif
    if (!fs::exists(gentl, ec)) return false;
    if (!fs::exists(r / "GenICam", ec)) return false;
    return true;
}

std::string parentOf(const std::string& p) {
    if (p.empty()) return {};
    return std::filesystem::path(p).parent_path().string();
}

#ifdef _WIN32
std::vector<std::string> registryRoots() {
    std::vector<std::string> found;
    const wchar_t* uninstall_keys[] = {
        L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall",
        L"SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall",
    };
    for (const wchar_t* key_path : uninstall_keys) {
        HKEY hkey = nullptr;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, key_path, 0, KEY_READ, &hkey) != ERROR_SUCCESS) continue;
        for (DWORD index = 0;; ++index) {
            wchar_t name[MAX_PATH];
            DWORD name_len = MAX_PATH;
            const LONG st =
                RegEnumKeyExW(hkey, index, name, &name_len, nullptr, nullptr, nullptr, nullptr);
            if (st == ERROR_NO_MORE_ITEMS) break;
            if (st != ERROR_SUCCESS) continue;

            HKEY sub = nullptr;
            if (RegOpenKeyExW(hkey, name, 0, KEY_READ, &sub) != ERROR_SUCCESS) continue;

            wchar_t display[512] = {0};
            DWORD display_len = sizeof(display);
            DWORD type = 0;
            if (RegQueryValueExW(sub, L"DisplayName", nullptr, &type,
                                 reinterpret_cast<LPBYTE>(display), &display_len) == ERROR_SUCCESS) {
                const std::wstring dn(display);
                if (dn.find(L"Galaxy") != std::wstring::npos ||
                    dn.find(L"Daheng") != std::wstring::npos) {
                    wchar_t loc[MAX_PATH] = {0};
                    DWORD loc_len = sizeof(loc);
                    if (RegQueryValueExW(sub, L"InstallLocation", nullptr, &type,
                                         reinterpret_cast<LPBYTE>(loc), &loc_len) == ERROR_SUCCESS) {
                        const std::filesystem::path p(loc);
                        if (!p.empty()) found.push_back(p.lexically_normal().string());
                    }
                }
            }
            RegCloseKey(sub);
        }
        RegCloseKey(hkey);
    }
    return found;
}

std::vector<std::string> defaultRootCandidates() {
    std::vector<std::string> out;
    const char* bases[] = {"ProgramFiles", "ProgramFiles(x86)"};
    for (const char* b : bases) {
        const std::string base = readEnv(b);
        if (base.empty()) continue;
        out.push_back(base + "\\Daheng Imaging\\GalaxySDK");
    }
    out.push_back("C:\\Program Files\\Daheng Imaging\\GalaxySDK");
    return out;
}
#endif

}  // namespace

std::string prepareSdkEnvironment(std::string* err) {
    namespace fs = std::filesystem;

    const std::string gentl0 = readEnv("GENICAM_GENTL64_PATH");
    const std::string genicam_root0 = readEnv("GALAXY_GENICAM_ROOT");
    const bool env_ok = !gentl0.empty() && !genicam_root0.empty() && fs::exists(gentl0);
    g_env_injected = !env_ok;

    if (env_ok) return parentOf(genicam_root0);  // <root>\GenICam -> <root>

    std::vector<std::string> candidates;
    const std::string explicit_root = readEnv("GALAXY_SDK_ROOT");
    if (!explicit_root.empty()) candidates.push_back(explicit_root);
    if (!genicam_root0.empty()) candidates.push_back(parentOf(genicam_root0));
    if (!gentl0.empty()) candidates.push_back(parentOf(parentOf(gentl0)));

#ifdef _WIN32
    for (auto& r : registryRoots()) candidates.push_back(std::move(r));
    for (auto& r : defaultRootCandidates()) candidates.push_back(std::move(r));
#else
    candidates.push_back("/opt/Daheng/GalaxySDK");
#endif

    std::string root;
    for (const auto& c : candidates) {
        if (looksLikeSdkRoot(c)) {
            root = c;
            break;
        }
    }
    if (root.empty()) {
        if (err) {
            *err =
                "找不到大恒 Galaxy SDK 的 GenTL 目录。确认 SDK 已安装，"
                "或设置环境变量 GALAXY_SDK_ROOT 指向 SDK 根目录"
                "（形如 C:\\Program Files\\Daheng Imaging\\GalaxySDK）。";
        }
        return {};
    }

    const std::string sep = sdkSeparator();
#ifdef _WIN32
    const std::string gentl_dir = root + sep + "GenTL" + sep + "Win64";
    const std::string apidll_dir = root + sep + "APIDll" + sep + "Win64";
    const std::string genicam_bin = root + sep + "GenICam" + sep + "bin" + sep + "Win64_x64";
#else
    const std::string gentl_dir = root + sep + "GenTL";
    const std::string apidll_dir = root + sep + "APIDll";
    const std::string genicam_bin = root + sep + "GenICam" + sep + "bin";
#endif

    writeEnv("GENICAM_GENTL64_PATH", gentl_dir);
    writeEnv("GALAXY_GENICAM_ROOT", root + sep + "GenICam");

    if (readEnv("GALAXY_GENICAM_CACHE").empty()) {
#ifdef _WIN32
        const std::string program_data = readEnv("ProgramData");
        const std::string cache =
            (program_data.empty() ? std::string("C:\\ProgramData") : program_data) +
            "\\Galaxy\\xml\\cache";
        std::error_code ec;
        fs::create_directories(cache, ec);
        writeEnv("GALAXY_GENICAM_CACHE", cache);
#endif
    }

    // .cti 与 GxIAPI 依赖的 dll 需要能被搜索到
    std::string path = readEnv("PATH");
    auto ensure = [&](const std::string& dir) {
        if (path.find(dir) == std::string::npos) path = dir + ";" + path;
    };
    ensure(apidll_dir);
    ensure(genicam_bin);
    writeEnv("PATH", path);

    return root;
}

bool sdkEnvNeedsRestart() { return g_env_injected; }

int relaunchSelf(std::string* err) {
#ifdef _WIN32
    // 防递归：新进程带着标记启动，直接继续跑
    if (!readEnv("CAMERA_SDK_ENV_READY").empty()) return -1;
    writeEnv("CAMERA_SDK_ENV_READY", "1");

    wchar_t exe_path[MAX_PATH * 2] = {0};
    if (GetModuleFileNameW(nullptr, exe_path, static_cast<DWORD>(std::size(exe_path))) == 0) {
        if (err) *err = "GetModuleFileNameW 失败";
        return -1;
    }
    std::wstring cmd_line = GetCommandLineW();

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe_path, cmd_line.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si,
                        &pi)) {
        if (err) *err = "重启自身失败（CreateProcessW 失败）";
        return -1;
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return static_cast<int>(code);
#else
    (void)err;
    return -1;
#endif
}

}  // namespace cam
