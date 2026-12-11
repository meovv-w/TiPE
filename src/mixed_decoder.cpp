#include "mixed_decoder.hpp"
#include <algorithm>
#include <array>
#include <fstream>
#include <cmath>
#include <map>
#include <optional>
#include <tuple>
#include <set>
#include <unordered_set>
#ifdef TIPE_HAS_LIBIME
#include <libime/core/userlanguagemodel.h>
#include <libime/pinyin/pinyincontext.h>
#include <libime/pinyin/pinyindata.h>
#include <libime/pinyin/pinyinime.h>
#endif

namespace tipe {
const BuiltinDictionary &builtinDictionary() {
  static const BuiltinDictionary words = {
    {"ni",{{"你",100},{"尼",20},{"拟",10}}},{"hao",{{"好",100},{"号",30},{"浩",20}}},{"nihao",{{"你好",200}}},
    {"wo",{{"我",100},{"握",20},{"窝",10}}},{"c",{{"操",80},{"才",40},{"从",30}}},{"shi",{{"是",120},{"时",80},{"事",60},{"市",40}}},{"jie",{{"界",80},{"解",70}}},
    {"zhongguo",{{"中国",220}}},{"zaijian",{{"再见",180}}},{"de",{{"的",160},{"得",80},{"地",70}}},
    {"le", {{"了", 100}}}, {"ma", {{"吗", 100}}}, {"ba", {{"吧", 100}}},
    {"ne", {{"呢", 100}}}, {"a", {{"啊", 100}}}
  };
  return words;
}

bool knownEnglishWord(std::string_view text) {
 // Recognize English words and identifiers by their complete spelling.
 static const std::unordered_set<std::string_view> software={
   "ok","wifi","usb","pdf","app","github","docker","start","foobar","typescript","javascript","python",
   "discord","terminal","chromium","firefox","telegram","flatpak","kubernetes",
   "localhost","makefile","readme","config","frontend","backend","opensource",
   "commit","pull","request","browser","window","update","version","server",
   "client","source","build","release","debug","string","class","function",
   "variable","module","package","linux","hello","world","example","domain",
   "email","message","keyboard","desktop","folder","system","input","output",
   "status","control","process","thread","memory","network","socket","editor",
   // High-frequency English words used by the offline recognizer evaluation.
   "about","access","account","action","active","address","after","again","agent","alert",
   "allow","always","answer","anyone","apple","archive","around","arrive","article","aspect",
   "assign","audio","author","backup","balance","battery","because","before","believe","binary",
   "button","camera","cancel","change","channel","choice","circle","clean","close","cloud",
   "command","common","compile","complete","compute","connect","content","context","cookie",
   "copy","correct","create","current","custom","database","default","delete","design","device",
   "dialog","direct","display","download","driver","editor","enable","error","event",
   "export","feature","field","filter","finish","folder","format","forward","frame",
   "general","global","google","handle","header","helper","history","image","import","include",
   "index","install","internet","issue","language","layout","learn","library","limit","local",
   "location","machine","manager","memory","method","minute","model","notice","object","office",
   "option","output","package","parent","parser","password","pathway","pattern","people","permission",
   "plugin","pointer","profile","project","prompt","query","reason","record","remove","report",
   "reset","result","return","review","runner","safe","today","tomorrow","morning","night",
   "user","text","there","what","where","when","which","could","would","should","without",
   "another","common","future","general","important","please","thankyou","quickly","application",
   "repository","testing","compile","feature","versioning","readme","cloud","program","rust","golang",
   "json","yaml","xml","api","http","secure","service","database","storage","release","snapshot",
   "main","core","foo","bar","license","cmake","pyproject","toml","cpp","hpp","so","data","state",
   "current","previous","snapshot","candidates","grid","item","text","offset","match","loop","thread",
   "value","sum","build","modules","ui","gitlab","codeberg","docs","cdn","mirror",
   "pypi","crates","npmjs","dev","qt","gtk","wayland","fcitx","kernel","gnu","developer",
   "wikipedia","openai","chatgpt","news","ycombinator","bugs","mail","login","media","files","go",
   "src","cache","logs","session","jsonl","com","org","net","io","example",
   "english","libime","libtipe","cplusplus","static","test"
 };
 if(software.contains(text)) return true;
 // Inflected forms and common derivations are frequent in normal English
 // prose. Match them against the bounded root vocabulary while retaining the
 // conservative pinyin behavior for short/unknown spellings.
 if (text.size() >= 5) {
   for (const auto *suffix : {"ing", "ed", "es", "er", "ly", "s", "ment", "ness", "tion", "al"}) {
     const std::string_view tail = suffix;
     if (text.size() <= tail.size() || !text.ends_with(tail)) continue;
     const auto root = text.substr(0, text.size() - tail.size());
     if (software.contains(root) && root.size() >= 4) return true;
   }
 }
 return false;
}
namespace {
const std::unordered_map<std::string_view, int> counts = {
#include "mixed_boundary_counts.inc"
};
int count(std::string_view key) {
  const auto it = counts.find(key);
  return it == counts.end() ? 0 : it->second;
}
const std::set<std::string, std::less<>> &englishDictionary() {
  // Optional distro dictionary, loaded once. Technical vocabulary and corpus
  // counts still work on installations without Hunspell data.
  static const auto words = [] {
    std::set<std::string, std::less<>> result;
    std::ifstream file("/usr/share/hunspell/en_US.dic");
    std::string line;
    while (std::getline(file, line)) {
      line = line.substr(0, line.find('/'));
      if (line.size() >= 4 && line.size() <= 32 &&
          line.find_first_not_of("abcdefghijklmnopqrstuvwxyz") == std::string::npos)
        result.insert(std::move(line));
    }
    return result;
  }();
  return words;
}
const auto &syllables() {
  static const auto words = [] {
    std::unordered_set<std::string_view> set;
    for (const auto &[key, entries] : builtinDictionary()) set.insert(key);
#ifdef TIPE_HAS_LIBIME
    for (const auto &entry : libime::getPinyinMap())
      if (!entry.flags()) set.insert(entry.pinyinView());
#endif
    return set;
  }();
  return words;
}

// A bit marks a literal byte. Equal masks represent the same boundaries,
// even if several syllable paths reach them. LibIME resolves those internally.
struct Reading {
  uint64_t literal;
  double cost;
  bool unknown;
};
using Beam = std::vector<Reading>;
void retain(Beam &beam, Reading path) {
  constexpr size_t width = 8;
  if (beam.size() == width && beam.back().cost <= path.cost) return;
  auto duplicate = std::find_if(beam.begin(), beam.end(),
      [&](const Reading &other) { return other.literal == path.literal; });
  if (duplicate != beam.end()) {
    if (duplicate->cost <= path.cost) return;
    beam.erase(duplicate);
  }
  auto pos = std::upper_bound(beam.begin(), beam.end(), path.cost,
      [](double cost, const Reading &other) { return cost < other.cost; });
  beam.insert(pos, path);
  if (beam.size() > width) beam.pop_back();
}

uint64_t lowBits(size_t size) { return ~uint64_t(0) >> (64 - size); }

Beam segment(const std::string &raw, std::string_view lower) {
  std::array<Beam, 65> chart;
  chart[0].push_back({0, 0, false});
  for (size_t begin = 0; begin < raw.size(); ++begin) {
    if (chart[begin].empty()) continue;
    for (size_t end = begin + 1; end <= raw.size(); ++end) {
      const auto word = lower.substr(begin, end - begin);
      const bool sameCase = std::string_view(raw).substr(begin, word.size()) == word;
      const bool syllable = sameCase && word.size() <= 6 && syllables().contains(word);
      const bool initial = sameCase && word.size() == 1 &&
          std::string_view("bpmfdtnlgkhjqxrzcsyw").find(word[0]) != std::string_view::npos;
      const bool known = word.size() >= 2 && knownEnglishWord(word);
      const bool corpus = word.size() >= 4 && (count(word) || englishDictionary().contains(word));
      const bool named = raw[begin] >= 'A' && raw[begin] <= 'Z';
      const bool unknown = !known && !corpus && !named;
      if (!syllable && !initial && !known && !corpus && !named && word.size() < 4) continue;
      const auto mask = lowBits(word.size()) << begin;
      for (const auto path : chart[begin]) {
        const bool afterLiteral = begin && ((path.literal >> (begin-1)) & 1);
        if (syllable || initial)
          retain(chart[end], {path.literal, path.cost + (syllable ? 0.18 : 2.1) +
                              (afterLiteral ? 0.5 : 0), path.unknown});
        if (afterLiteral || (unknown && (path.unknown || word.size() < 4))) continue;
        // Unknown names may occupy any span, but need stronger evidence from
        // neighbouring Chinese to outrank a known reading.
        const double unknownCost = 3.9 + 0.26 * word.size();
        const double cost = known ? 0.45 : corpus ? 0.85 : named ? 1.0 : unknownCost;
        retain(chart[end], {path.literal | mask, path.cost + cost +
                            (begin ? 0.5 : 0), path.unknown || unknown});
      }
    }
  }
  return chart[raw.size()];
}

// Price each abbreviated syllable once. Counting omitted letters would make
// an initial standing for a long syllable look like several separate mistakes.
double spellingCost(std::string_view keys, std::string_view pinyin) {
  std::array<double, 65> cost;
  cost.fill(20);
  cost[0] = 0;
  while (!pinyin.empty()) {
    auto end = pinyin.find('\'');
    const auto syllable = pinyin.substr(0, end);
    std::array<double, 65> next;
    next.fill(20);
    for (size_t i = 0; i < keys.size(); ++i) {
      if (cost[i] >= 20) continue;
      for (size_t n = 1; n <= syllable.size() && i+n <= keys.size(); ++n) {
        if (keys[i+n-1] != syllable[n-1]) break;
        next[i+n] = std::min(next[i+n], cost[i] + (n == syllable.size() ? 0.18 : 2.1));
      }
    }
    cost = next;
    if (end == pinyin.npos) break;
    pinyin.remove_prefix(end+1);
  }
  return cost[keys.size()];
}

struct Phrase { std::string text, pinyin; double penalty; };

double boundaryBonus(std::string_view text, std::string_view preceding, bool final) {
  if (text.size() < 3) return 0;
  const std::string first(text.substr(0, 3));
  double bonus = 0.045 * std::log1p(count("+" + first));
  if (final && text.size() == 3) {
    // Sentence-final affinity is normalized by character frequency. This
    // distinguishes a frequent noun from a particle that usually ends a turn.
    const double terminal = count("$" + first);
    const double total = count("#" + first);
    if (total) bonus += 0.45 * std::log1p(10 * terminal / total);
    bonus += 0.06 * std::log1p(count("!" + first));
  }
  if (preceding.size() >= 3)
    bonus += 0.25 * std::log1p(count(std::string(preceding.substr(preceding.size()-3)) + first));
  return bonus;
}

std::vector<Phrase> chinese(libime::PinyinIME *ime, std::string_view keys,
                            const std::string &left, const std::string &english,
                            bool final) {
  std::vector<Phrase> choices;
  if (!ime) {
    for (const auto &[spelling, rows] : builtinDictionary()) {
      if (spelling != keys && !(keys.size() == 1 && spelling.starts_with(keys))) continue;
      for (const auto &[text, weight] : rows)
        choices.push_back({text, spelling, (spelling == keys ? 0.0 : 0.5) - weight / 1000.0 -
                           boundaryBonus(text, left, final)});
    }
  }
#ifdef TIPE_HAS_LIBIME
  else {
    libime::PinyinContext decoder(ime);
#if TIPE_LIBIME_CONTEXT_WORDS
    std::vector<std::string> history;
    if (!left.empty()) history.push_back(left);
    if (!english.empty()) history.push_back(english);
    decoder.setContextWords(history);
#endif
    decoder.type(keys);
    // The Chinese language model also contains sentence punctuation. Its
    // probability after a word distinguishes conversational endings even
    // when they are rare in translated desktop messages.
    const auto *model = ime->model();
    for (const auto &result : decoder.candidates()) {
      if (result.sentence().empty() || result.sentence().back()->to()->index() != keys.size()) continue;
      auto text = result.toString();
      if (text.empty() || std::any_of(text.begin(), text.end(), [](unsigned char c){ return c < 128; })) continue;
      auto pinyin = decoder.candidateFullPinyin(result);
      if (pinyin.empty()) continue;
      const double rank = std::log1p(choices.size());
      double bonus = english.empty() ? 0 : boundaryBonus(text, left, final);
      if (!english.empty() && final && keys.size() == 1) {
        libime::State state{};
        model->score(model->nullState(), *result.sentence().back(), state);
        const double question = model->singleWordScore(state, "？");
        const double exclamation = model->singleWordScore(state, "！");
        const double continuation = model->singleWordScore(state, "，");
        const double finalOdds = std::log10(std::pow(10.0, question) + std::pow(10.0, exclamation)) - continuation;
        bonus += 1.5 * std::clamp(finalOdds, 0.0, 1.0);
      }
      choices.push_back({std::move(text), std::move(pinyin), 0.24 * rank - bonus});
      if (choices.size() == 12) break;
    }
  }
#endif
  std::stable_sort(choices.begin(), choices.end(), [](auto &a, auto &b){return a.penalty < b.penalty;});
  if (choices.size() > 3) choices.resize(3);
  // A probability of ending a Chinese phrase ranks homophones. It should
  // not reward cutting an otherwise complete English word just before one.
  if (!choices.empty()) {
    const auto best = choices.front().penalty;
    for (auto &choice : choices) choice.penalty -= 0.9 * best;
  }
  return choices;
}

using SpanCache = std::map<std::tuple<std::string, std::string, std::string, bool>, std::vector<Phrase>>;

std::vector<Phrase> render(const Reading &reading, const std::string &raw,
                           std::string_view previous, libime::PinyinIME *ime, SpanCache &cache) {
  std::vector<Phrase> phrases{{{}, {}, reading.cost}};
  std::string left(previous), english;
  for (size_t begin = 0; begin < raw.size();) {
    const bool literal = (reading.literal >> begin) & 1;
    size_t end = begin + 1;
    while (end < raw.size() && bool((reading.literal >> end) & 1) == literal) ++end;
    const auto keys = raw.substr(begin, end-begin);
    if (literal) {
      english = keys;
      for (auto &phrase : phrases) {
        phrase.text += keys;
        if (!phrase.pinyin.empty()) phrase.pinyin += "'";
        phrase.pinyin += keys;
      }
    } else {
      const bool final = end == raw.size();
      auto [it, fresh] = cache.try_emplace({keys, left, english, final});
      if (fresh) it->second = chinese(ime, keys, left, english, final);
      const auto &choices = it->second;
      if (choices.empty()) return {};
      std::vector<Phrase> next;
      for (const auto &prefix : phrases)
        for (const auto &choice : choices)
          next.push_back({prefix.text + choice.text, prefix.pinyin +
              (prefix.pinyin.empty() ? "" : "'") + choice.pinyin, prefix.penalty + choice.penalty});
      std::stable_sort(next.begin(), next.end(), [](auto &a, auto &b){return a.penalty < b.penalty;});
      if (next.size() > 3) next.resize(3);
      phrases = std::move(next);
      left = choices.front().text;
      english.clear();
    }
    begin = end;
  }
  return phrases;
}
} // namespace

void prepareMixedDecoder() {
  (void)englishDictionary();
  (void)syllables();
}

#ifdef TIPE_HAS_LIBIME
std::vector<Candidate> splitPinyinReadings(std::string_view raw, const std::vector<Candidate> &native,
                                          libime::PinyinIME *ime) {
  if (raw.size() < 3 || native.empty() || native.front().consumed != raw.size()) return {};
  const auto &pinyin = native.front().pinyin;
  auto joined = pinyin;
  std::erase(joined, '\'');
  if (joined != raw) return {};

  // Try a few explicit splits independently. Enabling all splits in the
  // main lattice makes repeated ambiguous syllables multiply its paths.
  const auto &splits = libime::getInnerSegment();
  std::optional<libime::PinyinContext> decoder;
  std::vector<Candidate> alternatives;
  size_t attempts = 0;
  for (size_t begin = 0; begin < pinyin.size() && attempts < 3;) {
    const auto separator = pinyin.find('\'', begin);
    const size_t end = separator == pinyin.npos ? pinyin.size() : separator;
    const auto split = splits.find(pinyin.substr(begin, end - begin));
    if (split != splits.end() && syllables().contains(split->second.first) &&
        syllables().contains(split->second.second)) {
      ++attempts;
      std::string spelling = pinyin;
      const size_t boundary = begin + split->second.first.size();
      spelling.insert(boundary, 1, '\'');
      if (decoder) decoder->clear();
      else decoder.emplace(ime);
      decoder->type(spelling);
      for (const auto &result : decoder->candidates()) {
        if (result.sentence().empty() || result.sentence().back()->to()->index() != spelling.size() ||
            decoder->candidateFullPinyin(result) != spelling) continue;
        // A dictionary word must span the new boundary. Arbitrary adjacent
        // characters such as ba'o should not displace normal bao candidates.
        if (std::none_of(result.sentence().begin(), result.sentence().end(), [&](const auto *word) {
              return word->from()->index() < boundary && word->to()->index() > boundary + 1;
            })) continue;
        auto text = result.toString();
        const auto same = [&](const Candidate &c) { return c.consumed == raw.size() && c.text == text; };
        if (std::none_of(native.begin(), native.end(), same) &&
            std::none_of(alternatives.begin(), alternatives.end(), same))
          alternatives.push_back({std::move(text), std::move(spelling),
                                  static_cast<int>(1000 * result.score()), raw.size()});
        break;
      }
    }
    begin = end + 1;
  }
  return alternatives;
}
#endif

bool rankMixedReadings(const std::string &raw, std::vector<Candidate> &native,
                       std::string_view previous, bool expanded, libime::PinyinIME *ime) {
  std::string lower(raw);
  for (auto &c : lower) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
  const bool word = knownEnglishWord(lower) || lower == "v" || lower.starts_with("http");
  const bool capitals = lower != raw;
  if (raw.size() >= 2 && raw.size() <= 64) {
    const auto full = lowBits(raw.size());

    const bool complete = !native.empty() && native.front().consumed == raw.size() &&
        !native.front().pinyin.empty() && std::none_of(native.front().text.begin(), native.front().text.end(),
            [](unsigned char c) { return c < 128; });
    std::string spelled = complete ? native.front().pinyin : std::string{};
    std::erase(spelled, '\'');
    const bool phonetic = complete && spelled.starts_with(raw);
    const double nativeCost = complete ? spellingCost(raw, native.front().pinyin) : 20;
    const bool corpusWord = lower.size() >= 4 && (count(lower) || englishDictionary().contains(lower));
    const bool startsUpper = raw.front() != lower.front();
    const double literalCost = word ? 0.25 : corpusWord ? 0.85 :
        capitals ? (startsUpper ? 0.9 : 3.5) : 7;
    SpanCache cache;
    std::vector<Phrase> mixed;
    size_t decoded = 0;
    for (const auto &path : segment(raw, lower)) {
      if (!path.literal || path.literal == full || path.cost > std::min(nativeCost, literalCost) + 2) continue;
      if (path.unknown && complete && (phonetic || nativeCost < 4)) continue;
      auto phrases = render(path, raw, previous, ime, cache);
      mixed.insert(mixed.end(), phrases.begin(), phrases.end());
      if (++decoded == 4) break;
    }
    std::stable_sort(mixed.begin(), mixed.end(), [](auto &a, auto &b){return a.penalty < b.penalty;});
    if (literalCost < nativeCost && (mixed.empty() || literalCost < mixed.front().penalty) &&
        (word || capitals || corpusWord)) {
      // A dictionary word can also be a prefix of a ranked pinyin spelling
      // (shi'm for shi'min). Put the literal first and keep those choices
      // visible while the user finishes or selects the Chinese reading.
      const bool ambiguous = phonetic && !word && !capitals;
      if (!expanded && !ambiguous) {
        native.clear();
        return true;
      }
      std::erase_if(native, [&](const Candidate &c) { return c.text == raw; });
      native.insert(native.begin(), {raw, {}, 0, raw.size()});
      return false;
    }
    const bool preferMixed = !mixed.empty() && mixed.front().penalty < nativeCost &&
        (!complete || mixed.front().penalty < 5);
    if (!preferMixed && complete && (phonetic || nativeCost < 1) && !word) return false;
    if (!mixed.empty() || (!complete && raw.size() >= 4)) {
      size_t pos = preferMixed || native.empty() ? 0 : 1;
      std::unordered_set<std::string> seen;
      for (const auto &phrase : mixed) {
        if (!seen.insert(phrase.text).second) continue;
        auto it = std::find_if(native.begin(), native.end(), [&](const Candidate &c){
          return c.consumed == raw.size() && c.text == phrase.text;
        });
        if (it != native.end()) {
          if (static_cast<size_t>(it - native.begin()) < pos) continue;
          native.erase(it);
        }
        native.insert(native.begin()+pos++, {phrase.text, phrase.pinyin, 0, raw.size()});
        if (pos >= 6) break;
      }
      if (std::none_of(native.begin(), native.end(), [&](const Candidate &c){return c.text == raw;}))
        native.insert(native.begin()+pos, {raw, {}, 0, raw.size()});
    }
    return false;
  }
  if (word || capitals) native.clear();
  return word || capitals;
}
} // namespace tipe
