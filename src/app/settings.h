// Preferences stored as "key=value" lines.
#pragma once
#include <map>

#include "util.h"

namespace mpx {

class Settings {
public:
    explicit Settings(std::string path);
    int get(const std::string& key, int fallback) const;
    std::vector<int> getList(const std::string& key, const std::vector<int>& fallback) const;
    void set(const std::string& key, int value);
    void setList(const std::string& key, const std::vector<int>& values);
    void erase(const std::string& key);

private:
    void save() const;
    std::string path_;
    std::map<std::string, std::string> values_;
};

} // namespace mpx
