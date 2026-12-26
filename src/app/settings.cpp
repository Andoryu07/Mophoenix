#include "settings.h"

#include <cstdlib>
#include <sstream>

namespace mpx {

Settings::Settings(std::string path) : path_(std::move(path)) {
    Bytes b;
    if (!readFile(path_, b)) return;
    std::istringstream in(std::string(b.begin(), b.end()));
    for (std::string line; std::getline(in, line);) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        size_t eq = line.find('=');
        if (eq != std::string::npos && eq > 0) values_[line.substr(0, eq)] = line.substr(eq + 1);
    }
}

int Settings::get(const std::string& key, int fallback) const {
    auto it = values_.find(key);
    if (it == values_.end()) return fallback;
    char* end = nullptr;
    long v = std::strtol(it->second.c_str(), &end, 10);
    return end == it->second.c_str() ? fallback : int(v);
}

std::vector<int> Settings::getList(const std::string& key, const std::vector<int>& fallback) const {
    auto it = values_.find(key);
    if (it == values_.end()) return fallback;
    std::vector<int> out;
    std::istringstream in(it->second);
    for (std::string part; std::getline(in, part, ',');) out.push_back(std::atoi(part.c_str()));
    return out;
}

void Settings::set(const std::string& key, int value) {
    values_[key] = std::to_string(value);
    save();
}

void Settings::setList(const std::string& key, const std::vector<int>& values) {
    std::string s;
    for (int v : values) s += (s.empty() ? "" : ",") + std::to_string(v);
    values_[key] = s;
    save();
}

void Settings::erase(const std::string& key) {
    if (values_.erase(key)) save();
}

void Settings::save() const {
    std::string s;
    for (auto& v : values_) s += v.first + "=" + v.second + "\n";
    writeFile(path_, reinterpret_cast<const u8*>(s.data()), s.size());
}

} // namespace mpx
