#pragma once
// sst-plugininfra's filesystem/import.h (its CMake configures the original), with the standard library's filesystem.

#include <filesystem>
#include <string>
#include <utility>

namespace fs = std::filesystem;

#define SST_PLUGINFRA_STD_FS 1

inline std::string path_to_string(const fs::path &path) { return path.generic_string(); }

template <typename T> inline fs::path string_to_path(T &&path) { return fs::path(std::forward<T>(path)); }

void string_to_path(fs::path) = delete;
