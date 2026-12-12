#pragma once
#include "tipe/core.hpp"

namespace libime { class PinyinIME; }

namespace tipe {
using BuiltinDictionary = std::unordered_map<std::string, std::vector<std::pair<std::string, int>>>;
const BuiltinDictionary &builtinDictionary();
void prepareMixedDecoder();
#ifdef TIPE_HAS_LIBIME
std::vector<Candidate> splitPinyinReadings(std::string_view raw, const std::vector<Candidate> &native,
                                          libime::PinyinIME *ime);
#endif
// A true result suppresses speculative readings. The engine can still show
// the original spelling without switching digits to candidate selection.
bool rankMixedReadings(const std::string &raw, std::vector<Candidate> &native,
                       std::string_view previous, bool expanded, libime::PinyinIME *ime);
bool knownEnglishWord(std::string_view word);
}
