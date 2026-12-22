#pragma once
#include <map>
#include <string>

// 简单的 key=value 配置文件读取器。
class Config {
public:
    bool load(const std::string& path, std::string& err);
    std::string getString(const std::string& key, const std::string& defaultVal) const;
    int getInt(const std::string& key, int defaultVal) const;
private:
    std::map<std::string, std::string> values_;
};
