#pragma once
#include <cassert>
#include <fstream>
#include <string>
#include <vector>

namespace tipe::test {
struct Row { std::string raw, expected; };

inline std::vector<Row> read_rows(const std::string &filename="quality.tsv") {
  std::vector<Row> rows;
  std::ifstream f(std::string(TIPE_QUALITY_DATA_DIR) + "/"+filename);
  assert(f && "quality corpus is part of the source tree");
  std::string line;
  while (std::getline(f, line)) {
    if (line.empty() || line[0] == '#') continue;
    const auto tab = line.find('\t');
    assert(tab != std::string::npos);
    const auto alternate = line.find('\t', tab + 1);
    std::string expected = line.substr(tab + 1, alternate - (tab + 1));
#ifdef TIPE_QUALITY_ALTERNATE
    if (alternate != std::string::npos) expected = line.substr(alternate + 1);
#endif
    rows.push_back({line.substr(0, tab), expected});
  }
  assert(!rows.empty());
  return rows;
}
}
