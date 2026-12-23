// CTC beam search over subword tokens that prefers sentences made of known words.
#pragma once

#include <cstddef>
#include <cstdint>

#include "stt_lm.h"

namespace speech
{

    // Words that are not in the language model but should be recognised, such as names
    class ExtraWords
    {
    public:
        static constexpr uint32_t kNone{0xffff};

        void Clear(void) { count_ = 0; }
        // Words separated by spaces or commas; letters and ' only. Returns false if a word
        // was left out because of other characters or because there is no more room.
        bool Add(const char *words);
        uint32_t Root(void) const { return count_ > 0 ? 0 : kNone; }
        uint32_t Child(uint32_t node, uint32_t code) const;
        bool IsWord(const uint32_t node) const { return nodes_[node].word; }

    private:
        static constexpr uint32_t kMaxNodes{512};
        struct Node
        {
            uint8_t code;
            bool word;
            uint16_t child, sibling; // 0 = none
        };
        Node nodes_[kMaxNodes];
        uint32_t count_{0};
    };

    // Weights, tuned on the development set described in README.md. Units are natural
    // logarithms of probabilities.
    struct DecoderWeights
    {
        float lm{0.4f};             // factor for the language model
        float word{0.8f};           // bonus for each word, against dropping short ones
        float extra{1.0f};          // language model cost of an extra word, very likely
        float unknown{7.0f};        // cost of an unknown word
        float unknown_letter{0.8f}; // and of each letter once it is unknown
        float blank{1.9f};          // cost of a frame without a token
        float beam{10.0f};          // drop hypotheses this much worse than the best
        float token{8.0f};          // ignore tokens this much less likely than the best in the frame
        uint32_t max_beam{24};
        uint32_t max_tokens{24};
    };

    struct DecoderCounters
    {
        uint32_t extensions, merges, trie_steps, lm_lookups;
    };

    inline constexpr uint32_t kMaxBeam{128};

    // logits: [rows, conformer vocabulary + blank]. Writes text the way conformer::Decode()
    // does: always terminated, whole tokens only. Returns the length of the complete text, or
    // -1 if there was no memory. Takes its memory from tlib::heap and wipes it.
    int32_t BeamDecode(const float *logits, uint32_t rows, const LanguageModel &lm, const ExtraWords &extra,
                       const DecoderWeights &weights, char *buffer, size_t buffer_size, DecoderCounters *counters = nullptr);

} // namespace speech
