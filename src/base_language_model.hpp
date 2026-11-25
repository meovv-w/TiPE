#pragma once
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <libime/core/lattice.h>
#include <libime/core/userlanguagemodel.h>

namespace tipe {
// TiPE never trains LibIME's history: its scoped personal model is separate.
// Preserve UserLanguageModel's empty-history mixture exactly, while avoiding
// its repeated trie probes/code extraction for every lattice edge. Calling
// LanguageModel directly without this mixture would change rare-word scores.
class BaseLanguageModel final : public libime::UserLanguageModel {
 public:
  explicit BaseLanguageModel(const char *path):libime::UserLanguageModel(path),
    history_floor_(history().unknownPenalty()),
    base_weight_(std::log10(1-historyWeight())),
    empty_history_score_(history_floor_+std::log10(historyWeight())),
    unknown_word_(unknown()) {}
  bool isUnknown(libime::WordIndex word, std::string_view) const override {
    // With no LibIME user history, an unknown base dictionary ID cannot
    // become known through a per-word lookup in that history.
    return word == unknown_word_;
  }
  float score(const libime::State &state,const libime::WordNode &word,
              libime::State &out) const override {
    // LibIME revisits the same language-model edges in overlapping lattices
    // while the spelling grows. Only dictionary IDs and opaque model states
    // participate here. The exact key comparison also handles hash collisions.
    std::array<uint32_t, 5> history;
    std::memcpy(history.data(), state.data(), sizeof(history));
    const auto word_id = word.idx();
    const auto hash = word_id * 0x9e3779b9U ^ history[0] * 0x846ca68bU ^
                      history[1] * 0x85ebca6bU ^ history[2] * 0xc2b2ae35U ^
                      history[3] * 0x27d4eb2fU ^ history[4] * 0x165667b1U;
    auto &transition = transitions_[hash >> (32-std::countr_zero(kTransitionCount))];
    if (transition.valid && transition.word == word_id && state == transition.from) {
      out = transition.to;
      return transition.score;
    }
    out={};
    const float result = mixHistory(libime::LanguageModel::score(state,word,out));
    transition = {word_id, state, out, result, true};
    return result;
  }

 private:
  float mixHistory(float base) const {
    // A mixture with a lower probability cannot improve the base score.
    // Use a tenfold margin so floating-point rounding near equality still
    // takes the original formula; ordinary edges need no logarithm at all.
    if(base>history_floor_+1.0F)return base;
    // KenLM uses discrete probabilities/backoffs. Different words/paths can
    // reach the same base float even within the first decode of a new input.
    // Memoize only this pure scalar calculation, with exact bit keys and a
    // fixed 2 KiB table, never candidate lists or user spellings. The model
    // itself is owned by this thread's shared decoder data.
    const auto bits=std::bit_cast<uint32_t>(base);
    auto &cached=score_cache_[(bits*2654435761U)>>24];
    if(cached.bits==bits)return cached.result;
    const float a=base+base_weight_,b=empty_history_score_;
    const float difference=std::min(a,b)-std::max(a,b);
    // Same base-10 log-sum formula as libime 1.1; underflow contributes zero.
    static const float log_10=std::log(10);
    const float addition=std::log1p(std::pow(10,difference))/log_10;
    const auto result=std::max(base,std::max(a,b)+addition);
    cached={bits,result};
    return result;
  }
  const float history_floor_,base_weight_,empty_history_score_;
  const libime::WordIndex unknown_word_;
  struct CachedScore {uint32_t bits{};float result{};};
  mutable std::array<CachedScore,256> score_cache_{};
  struct Transition {
    libime::WordIndex word{};
    libime::State from{}, to{};
    float score{};
    bool valid{};
  };
  static constexpr unsigned kTransitionCount = 8192;
  mutable std::array<Transition, kTransitionCount> transitions_{};
};

} // namespace tipe
