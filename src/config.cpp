#include "config.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <sstream>

namespace cam {
namespace {

std::string trim(const std::string& s) {
    const char* ws = " \t\r\n";
    const size_t b = s.find_first_not_of(ws);
    if (b == std::string::npos) return "";
    const size_t e = s.find_last_not_of(ws);
    return s.substr(b, e - b + 1);
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// 去掉行内注释：引号外的首个 '#'（且前面是空白）起截断
std::string stripComment(const std::string& s) {
    bool in_single = false, in_double = false;
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (c == '\'' && !in_double) in_single = !in_single;
        else if (c == '"' && !in_single) in_double = !in_double;
        else if (c == '#' && !in_single && !in_double) {
            if (i == 0 || std::isspace(static_cast<unsigned char>(s[i - 1]))) return s.substr(0, i);
        }
    }
    return s;
}

std::string unquote(const std::string& s) {
    if (s.size() >= 2) {
        const char a = s.front(), b = s.back();
        if ((a == '"' && b == '"') || (a == '\'' && b == '\'')) return s.substr(1, s.size() - 2);
    }
    return s;
}

bool toLongLong(const std::string& s, long long& out) {
    if (s.empty()) return false;
    char* end = nullptr;
    errno = 0;
    const long long v = std::strtoll(s.c_str(), &end, 10);
    if (errno != 0 || end == s.c_str() || *end != '\0') return false;
    out = v;
    return true;
}

bool toDouble(const std::string& s, double& out) {
    if (s.empty()) return false;
    char* end = nullptr;
    errno = 0;
    const double v = std::strtod(s.c_str(), &end);
    if (errno != 0 || end == s.c_str() || *end != '\0') return false;
    out = v;
    return true;
}

bool toBool(const std::string& s, bool& out) {
    const std::string v = lower(trim(s));
    if (v == "true" || v == "1" || v == "on" || v == "yes" || v == "enable" || v == "enabled") {
        out = true;
        return true;
    }
    if (v == "false" || v == "0" || v == "off" || v == "no" || v == "disable" || v == "disabled") {
        out = false;
        return true;
    }
    return false;
}

// 编辑距离，用于“未知键 -> 你是不是想写 X”
size_t editDistance(const std::string& a, const std::string& b) {
    const size_t n = a.size(), m = b.size();
    std::vector<size_t> prev(m + 1), cur(m + 1);
    for (size_t j = 0; j <= m; ++j) prev[j] = j;
    for (size_t i = 1; i <= n; ++i) {
        cur[0] = i;
        for (size_t j = 1; j <= m; ++j) {
            const size_t cost = (a[i - 1] == b[j - 1]) ? 0 : 1;
            cur[j] = std::min({prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + cost});
        }
        std::swap(prev, cur);
    }
    return prev[m];
}

using Setter = std::function<bool(const std::string& value, AppConfig& cfg, std::string* err)>;

struct KeyTable {
    std::map<std::string, Setter> setters;
    KeyTable() {
        auto add = [this](std::initializer_list<const char*> names, Setter fn) {
            for (const char* n : names) setters.emplace(n, fn);
        };

        // ---- 相机参数 ----
        add({"camera.serial", "camera.sn"},
            [](const std::string& v, AppConfig& c, std::string*) {
                c.camera.serial = v;
                return true;
            });
        add({"camera.index"}, [](const std::string& v, AppConfig& c, std::string* err) {
            long long n = 0;
            if (!toLongLong(v, n)) {
                if (err) *err = "camera.index 必须是整数，当前: " + v;
                return false;
            }
            c.camera.index = static_cast<int>(n);
            return true;
        });
        add({"camera.pixel_format", "camera.pixelformat"},
            [](const std::string& v, AppConfig& c, std::string*) {
                c.camera.pixel_format = v;
                return true;
            });
        add({"camera.width"}, [](const std::string& v, AppConfig& c, std::string* err) {
            long long n = 0;
            if (!toLongLong(v, n) || n < 0) {
                if (err) *err = "camera.width 必须是非负整数，当前: " + v;
                return false;
            }
            c.camera.width = static_cast<int>(n);
            return true;
        });
        add({"camera.height"}, [](const std::string& v, AppConfig& c, std::string* err) {
            long long n = 0;
            if (!toLongLong(v, n) || n < 0) {
                if (err) *err = "camera.height 必须是非负整数，当前: " + v;
                return false;
            }
            c.camera.height = static_cast<int>(n);
            return true;
        });
        add({"camera.exposure_us", "camera.exposure", "camera.exposure_time"},
            [](const std::string& v, AppConfig& c, std::string* err) {
                double d = 0;
                if (!toDouble(v, d)) {
                    if (err) *err = "camera.exposure_us 必须是数字（微秒），当前: " + v;
                    return false;
                }
                c.camera.exposure_us = d;  // <0 表示不改动
                return true;
            });
        add({"camera.gain_db", "camera.gain"},
            [](const std::string& v, AppConfig& c, std::string* err) {
                double d = 0;
                if (!toDouble(v, d)) {
                    if (err) *err = "camera.gain_db 必须是数字（dB），当前: " + v;
                    return false;
                }
                c.camera.gain_db = d;  // <0 表示不改动
                return true;
            });
        add({"camera.trigger", "camera.trigger_mode"},
            [](const std::string& v, AppConfig& c, std::string* err) {
                const std::string s = lower(trim(v));
                if (s.empty()) return true;
                if (s.find("cont") == 0 || s == "off" || s == "false" || s == "free" || s == "none") {
                    c.camera.software_trigger = false;
                    return true;
                }
                if (s == "software" || s == "soft" || s == "on" || s == "true" || s == "trigger") {
                    c.camera.software_trigger = true;
                    return true;
                }
                if (err) {
                    *err = "camera.trigger 取值非法: " + v +
                           "（可用 continuous / software、on / off）";
                }
                return false;
            });
        add({"camera.gamma"}, [](const std::string& v, AppConfig& c, std::string* err) {
            double d = 0;
            if (!toDouble(v, d)) {
                if (err) *err = "camera.gamma 必须是数字（1.0 = 线性），当前: " + v;
                return false;
            }
            c.camera.gamma = d;  // <0 表示不改动
            return true;
        });
        add({"camera.offset_x", "camera.x"},
            [](const std::string& v, AppConfig& c, std::string* err) {
                long long n = 0;
                if (!toLongLong(v, n)) {
                    if (err) *err = "camera.offset_x 必须是整数，当前: " + v;
                    return false;
                }
                c.camera.offset_x = (n < 0) ? -1 : static_cast<int>(n);  // <0 = 设 ROI 时归零
                return true;
            });
        add({"camera.offset_y", "camera.y"},
            [](const std::string& v, AppConfig& c, std::string* err) {
                long long n = 0;
                if (!toLongLong(v, n)) {
                    if (err) *err = "camera.offset_y 必须是整数，当前: " + v;
                    return false;
                }
                c.camera.offset_y = (n < 0) ? -1 : static_cast<int>(n);
                return true;
            });
        add({"camera.frame_rate_enable", "camera.fps_enable"},
            [](const std::string& v, AppConfig& c, std::string* err) {
                bool b = false;
                if (!toBool(v, b)) {
                    if (err) *err = "camera.frame_rate_enable 必须是 true/false，当前: " + v;
                    return false;
                }
                c.camera.frame_rate_enable = b;
                return true;
            });
        add({"camera.frame_rate", "camera.fps"},
            [](const std::string& v, AppConfig& c, std::string* err) {
                double d = 0;
                if (!toDouble(v, d) || d < 0) {
                    if (err) *err = "camera.frame_rate 必须是非负数（fps），当前: " + v;
                    return false;
                }
                c.camera.frame_rate = d;  // <=0 表示不改动
                return true;
            });
        add({"camera.buffer_count", "camera.buffers"},
            [](const std::string& v, AppConfig& c, std::string* err) {
                long long n = 0;
                if (!toLongLong(v, n) || n < 0) {
                    if (err) *err = "camera.buffer_count 必须是非负整数，当前: " + v;
                    return false;
                }
                c.camera.buffer_count = static_cast<int>(n);
                return true;
            });

        // ---- 采集循环 ----
        add({"capture.ring_capacity", "camera.ring_capacity", "capture.queue_size"},
            [](const std::string& v, AppConfig& c, std::string* err) {
                long long n = 0;
                if (!toLongLong(v, n) || n <= 0) {
                    if (err) *err = "capture.ring_capacity 必须是正整数，当前: " + v;
                    return false;
                }
                c.camera.ring_capacity = static_cast<int>(n);
                return true;
            });
        add({"capture.dq_timeout_ms", "capture.timeout_ms"},
            [](const std::string& v, AppConfig& c, std::string* err) {
                long long n = 0;
                if (!toLongLong(v, n) || n <= 0) {
                    if (err) *err = "capture.dq_timeout_ms 必须是正整数，当前: " + v;
                    return false;
                }
                c.camera.dq_timeout_ms = static_cast<uint32_t>(n);
                return true;
            });
        add({"capture.frames", "capture.count"},
            [](const std::string& v, AppConfig& c, std::string* err) {
                long long n = 0;
                if (!toLongLong(v, n) || n < 0) {
                    if (err) *err = "capture.frames 必须是非负整数，当前: " + v;
                    return false;
                }
                c.frames = n;
                return true;
            });
        add({"capture.seconds", "capture.duration"},
            [](const std::string& v, AppConfig& c, std::string* err) {
                double d = 0;
                if (!toDouble(v, d) || d < 0) {
                    if (err) *err = "capture.seconds 必须是非负数，当前: " + v;
                    return false;
                }
                c.seconds = d;
                return true;
            });

        // ---- 输出 ----
        add({"output.dump_dir", "output.dir"},
            [](const std::string& v, AppConfig& c, std::string*) {
                c.dump_dir = v;
                return true;
            });
        add({"output.dump_every", "output.every"},
            [](const std::string& v, AppConfig& c, std::string* err) {
                long long n = 0;
                if (!toLongLong(v, n) || n < 0) {
                    if (err) *err = "output.dump_every 必须是非负整数，当前: " + v;
                    return false;
                }
                c.dump_every = static_cast<int>(n);
                return true;
            });
    }

    std::string suggest(const std::string& key) const {
        std::string best;
        size_t best_d = 4;  // 距离 >= 4 视为不相关
        for (const auto& kv : setters) {
            const size_t d = editDistance(key, kv.first);
            if (d < best_d) {
                best_d = d;
                best = kv.first;
            }
        }
        return best;
    }
};

const KeyTable& keyTable() {
    static const KeyTable table;
    return table;
}

}  // namespace

std::string defaultConfigPath() {
    namespace fs = std::filesystem;
    std::error_code ec;
    for (const char* p : {"config/camera.yaml", "config/camara.yaml"}) {
        if (fs::exists(p, ec)) return p;
    }
    return "config/camera.yaml";
}

bool loadConfigFile(const std::string& path, AppConfig* out, ConfigLoadInfo* info, std::string* err) {
    if (out == nullptr) return false;

    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) return false;  // 不存在 = 用默认值，不算错误

    if (info) info->path = path;

    std::string text((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF &&
        static_cast<unsigned char>(text[1]) == 0xBB && static_cast<unsigned char>(text[2]) == 0xBF) {
        text.erase(0, 3);  // 去 UTF-8 BOM
    }

    const KeyTable& table = keyTable();
    std::vector<std::pair<int, std::string>> sections;  // (缩进, 名字)

    std::istringstream iss(text);
    std::string raw;
    int line_no = 0;
    while (std::getline(iss, raw)) {
        ++line_no;
        if (!raw.empty() && raw.back() == '\r') raw.pop_back();

        const std::string line = stripComment(raw);
        if (trim(line).empty()) continue;

        int indent = 0;
        while (indent < static_cast<int>(line.size()) && line[indent] == ' ') ++indent;
        if (indent < static_cast<int>(line.size()) && line[indent] == '\t') {
            if (err) *err = "第 " + std::to_string(line_no) + " 行用了 Tab 缩进，请改用空格";
            return false;
        }

        const std::string content = trim(line);
        const size_t colon = content.find(':');
        if (colon == std::string::npos) {
            if (err) *err = "第 " + std::to_string(line_no) + " 行不是 key: value 形式: " + content;
            return false;
        }

        const std::string key = trim(content.substr(0, colon));
        const std::string value = trim(unquote(trim(content.substr(colon + 1))));

        if (key.empty()) {
            if (err) *err = "第 " + std::to_string(line_no) + " 行的键名为空";
            return false;
        }

        // 维护 section 栈：弹出缩进 >= 当前层级的旧 section
        while (!sections.empty() && sections.back().first >= indent) sections.pop_back();

        if (value.empty()) {  // 这是一个 section
            sections.emplace_back(indent, key);
            continue;
        }

        std::string full = key;
        for (const auto& s : sections) full = s.second + "." + full;

        const auto it = table.setters.find(full);
        if (it == table.setters.end()) {
            if (info) {
                std::string msg = "第 " + std::to_string(line_no) + " 行: 未知配置项 " + full;
                const std::string hint = table.suggest(full);
                if (!hint.empty()) msg += "，是否想写 " + hint + "？";
                msg += "（该项已忽略）";
                info->warnings.push_back(msg);
            }
            continue;
        }

        std::string detail;
        if (!it->second(value, *out, &detail)) {
            if (err) *err = "第 " + std::to_string(line_no) + " 行: " + detail;
            return false;
        }

        // 容错纠正的取值给出提示（例如 continues）
        if (full == "camera.trigger" || full == "camera.trigger_mode") {
            const std::string lv = lower(value);
            if (lv.find("cont") == 0 && lv != "continuous") {
                if (info) {
                    info->warnings.push_back("第 " + std::to_string(line_no) + " 行: trigger 取值 '" +
                                             value + "' 已按 continuous 处理（建议写 continuous）");
                }
            }
        }
    }

    return true;
}

void printConfig(const AppConfig& cfg, const ConfigLoadInfo* info) {
    const CameraConfig& c = cfg.camera;
    std::printf("配置来源: %s\n",
                (info && !info->path.empty()) ? info->path.c_str() : "(内置默认值，未读取文件)");
    std::printf("\n[camera]\n");
    std::printf("  serial        : %s\n", c.serial.empty() ? "(空 = 按 index 选)" : c.serial.c_str());
    std::printf("  index         : %d\n", c.index);
    std::printf("  pixel_format  : %s\n",
                c.pixel_format.empty() ? "(不改动，沿用设备当前值)" : c.pixel_format.c_str());
    std::printf("  width x height: %d x %d%s\n", c.width, c.height,
                (c.width > 0 && c.height > 0) ? "" : "  (0 = 沿用设备 ROI)");
    std::printf("  exposure_us   : %.1f%s\n", c.exposure_us, c.exposure_us < 0 ? "  (<0 = 不改动)" : "");
    std::printf("  gain_db       : %.1f%s\n", c.gain_db, c.gain_db < 0 ? "  (<0 = 不改动)" : "");
    std::printf("  gamma         : %.2f%s\n", c.gamma, c.gamma < 0 ? "  (<0 = 不改动，1.0 = 线性)" : "");
    std::printf("  offset_x/y    : %d / %d%s\n", c.offset_x, c.offset_y,
                (c.offset_x < 0 || c.offset_y < 0) ? "  (<0 = 设 ROI 时归零)" : "");
    if (c.frame_rate_enable) {
        std::printf("  frame_rate    : 使能，%.2f fps%s\n", c.frame_rate,
                    c.frame_rate <= 0 ? "  (<=0 只使能不赋值)" : "");
    } else {
        std::printf("  frame_rate    : 未使能（相机自行决定帧率）\n");
    }
    std::printf("  trigger       : %s\n", c.software_trigger ? "software" : "continuous");
    std::printf("  buffer_count  : %d\n", c.buffer_count);
    std::printf("\n[capture]\n");
    std::printf("  ring_capacity : %d   (应用侧队列，满则丢最旧)\n", c.ring_capacity);
    std::printf("  dq_timeout_ms : %u\n", c.dq_timeout_ms);
    std::printf("  frames        : %lld%s\n", cfg.frames, cfg.frames == 0 ? "  (0 = 不限)" : "");
    std::printf("  seconds       : %.1f%s\n", cfg.seconds, cfg.seconds <= 0 ? "  (0 = 不限)" : "");
    std::printf("\n[output]\n");
    std::printf("  dump_dir      : %s\n", cfg.dump_dir.c_str());
    std::printf("  dump_every    : %d%s\n", cfg.dump_every, cfg.dump_every == 0 ? "  (0 = 不存图)" : "");

    if (info && !info->warnings.empty()) {
        std::printf("\n[注意] 配置有 %zu 处需要确认:\n", info->warnings.size());
        for (const auto& w : info->warnings) std::printf("  - %s\n", w.c_str());
    }
}

}  // namespace cam
