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
// Rank whole-input readings alongside native candidates. A confident literal
// is presented as plain preedit and committed by the existing literal path.
bool rankMixedReadings(const std::string &raw, std::vector<Candidate> &native,
                       std::string_view previous, bool expanded, libime::PinyinIME *ime);
bool knownEnglishWord(std::string_view word);
}
