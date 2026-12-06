#pragma once

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string_view>

namespace tipe::painter {

enum class Theme { Dark, WarmLight };

inline std::filesystem::path theme_path() {
  if (const char *xdg = std::getenv("XDG_CONFIG_HOME"); xdg && *xdg == '/')
    return std::filesystem::path(xdg) / "tipe/candidate-theme";
  if (const char *home = std::getenv("HOME"); home && *home == '/')
    return std::filesystem::path(home) / ".config/tipe/candidate-theme";
  return {};
}

inline Theme read_theme() {
  if (const char *override_value = std::getenv("TIPE_CANDIDATE_THEME")) {
    if (std::string_view(override_value) == "light") return Theme::WarmLight;
    if (std::string_view(override_value) == "dark") return Theme::Dark;
  }
  const auto path = theme_path();
  if (path.empty()) return Theme::Dark;
  std::ifstream file(path);
  char value[16]{};
  if (file.getline(value, sizeof(value)) && std::string_view(value) == "light")
    return Theme::WarmLight;
  return Theme::Dark;
}

} // namespace tipe::painter
