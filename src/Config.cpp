#include "Config.h"
#include "Util.h"
#include <fstream>
#include <sstream>

bool Config::load(const std::string& path, std::string& err) {
    std::ifstream in(path);
    if (!in) {
        err = "cannot open config file: " + path;
        return false;
    }
    values_.clear();
    std::string line;
    std::string section;
    int lineNo = 0;
    while (std::getline(in, line)) {
        ++lineNo;
        // 去掉 Windows CRLF 与 UTF-8 BOM
        if (lineNo == 1 && line.size() >= 3 &&
            static_cast<unsigned char>(line[0]) == 0xEF &&
            static_cast<unsigned char>(line[1]) == 0xBB &&
            static_cast<unsigned char>(line[2]) == 0xBF) {
            line.erase(0, 3);
        }
        std::string s = util::trim(line);
        if (s.empty() || s[0] == '#' || s[0] == ';') continue;
        // 解析 INI 的 [section] 标题行；section 内的 key 会加上 "section." 前缀
        if (s.front() == '[' && s.back() == ']') {
            section = util::trim(s.substr(1, s.size() - 2));
            continue;
        }
        size_t eq = s.find('=');
        if (eq == std::string::npos) {
            err = "invalid config line " + std::to_string(lineNo) + ": " + s;
            return false;
        }
        std::string key = util::trim(s.substr(0, eq));
        std::string val = util::trim(s.substr(eq + 1));
        if (!section.empty()) key = section + "." + key;
        values_[key] = val;
    }
    return true;
}

std::string Config::getString(const std::string& key, const std::string& defaultVal) const {
    auto it = values_.find(key);
    if (it == values_.end() || it->second.empty()) return defaultVal;
    return it->second;
}

int Config::getInt(const std::string& key, int defaultVal) const {
    auto it = values_.find(key);
    if (it == values_.end() || it->second.empty()) return defaultVal;
    char* end = nullptr;
    long v = std::strtol(it->second.c_str(), &end, 10);
    if (end == it->second.c_str() || *end != '\0') return defaultVal;
    return static_cast<int>(v);
}
