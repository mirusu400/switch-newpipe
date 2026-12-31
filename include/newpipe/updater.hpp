#pragma once

#include <cstddef>
#include <optional>
#include <string>

namespace newpipe {
void set_update_path(const char* path);
void check_for_updates();

namespace update {
struct Release {
    std::string tag;
    std::string digest;
    std::size_t size;
};
bool safe_path(const std::string& path);
bool newer(const std::string& candidate, const std::string& current);
std::optional<Release> select_release(const std::string& json, bool beta);
bool verify(const std::string& path, const Release& release, const std::string& sums);
bool replace(const std::string& path);
} // namespace update
} // namespace newpipe
