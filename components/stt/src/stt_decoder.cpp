#include "stt_decoder.h"

#include <algorithm>
#include <cmath>
#include <new>

#include <conformer_tokenizer.h>
#include <tlib_heap.h>

namespace speech
{

    using conformer::kBlankToken;
    using conformer::Piece;

    namespace
    {

        constexpr uint32_t kNone{LanguageModel::kNone};
        constexpr float kNever{-1e30f};
        constexpr uint32_t kColumns{kBlankToken + 1};
        constexpr uint16_t kNoTrace{0xffff};

        // 1-26 a-z, 27 ', 0 anything else
        uint32_t Code(const char c)
        {
            return c >= 'a' && c <= 'z' ? c - 'a' + 1 : c == '\'' ? 27 : 0;
        }

        // log(exp(a) + exp(b))
        float LogAdd(const float a, const float b)
        {
            const float high{std::max(a, b)}, difference{std::fabs(a - b)};
            return difference > 8.0f ? high : high + std::log1p(std::exp(-difference));
        }

        // The word that is being written
        struct Partial
        {
            uint32_t node;    // in the language model, kNone if there is no such word
            uint16_t extra;   // in the extra words
            uint16_t letters;
            uint32_t hash;
            float ahead;      // already included in the scores for this word
        };

        struct Hypothesis
        {
            // Everything that decides what can follow: hypotheses with the same state compete
            Partial partial;
            uint32_t previous; // word before this one
            uint32_t token;    // the last one

            uint32_t text;       // hash of the complete text
            float blank, letter; // score of all paths that end in a blank, and of the others
            uint16_t trace;      // tokens before the last one, if fresh, otherwise all of them
            bool fresh;

            float Score(void) const { return std::max(blank, letter); }
        };

        struct Trace
        {
            uint16_t parent, token;
        };

        struct Memory
        {
            void *data;
            size_t size;
            Memory(const tlib::heap::Type type, const size_t bytes) : data(tlib::heap::Allocate(type, bytes)), size(bytes) {}
            ~Memory()
            {
                if (data != nullptr)
                {
                    std::memset(data, 0, size);
                    tlib::heap::Free(data);
                }
            }
        };

        class Search
        {
        public:
            Search(const LanguageModel &lm, const ExtraWords &extra, const DecoderWeights &weights, Hypothesis *memory,
                   Trace *traces, DecoderCounters &counters)
                : lm_(lm), extra_(extra), w_(weights), now_(memory), next_(memory + weights.max_beam), traces_(traces),
                  n_(counters)
            {
                now_[0] = Hypothesis{};
                now_[0].partial = Start();
                now_[0].previous = lm_.Boundary();
                now_[0].token = kBlankToken;
                now_[0].letter = kNever;
                now_[0].trace = kNoTrace;
                now_count_ = 1;
            }

            void Frame(const float *logits);
            // True once a token was more likely than the blank in some frame. If that never
            // happens there was no speech, and w_.blank must not make words out of noise.
            bool Speech(void) const { return speech_; }
            // Returns the last trace of the best sentence
            uint16_t Finish(void);
            const Trace &At(const uint16_t i) const { return traces_[i]; }

        private:
            struct Candidate
            {
                uint32_t token;
                float score;
                bool starts_word;
                Partial partial; // after this token, if it starts a word
            };
            static constexpr uint32_t kMaxTokens{48};

            Partial Start(void) const { return Partial{0, static_cast<uint16_t>(extra_.Root()), 0, 0, 0.0f}; }
            Partial Append(Partial partial, const char *letters);
            float EndWord(const Partial &partial, uint32_t previous, uint32_t *word);
            uint32_t PickTokens(const float *logits, float best);
            void Insert(const Hypothesis &h);

            const LanguageModel &lm_;
            const ExtraWords &extra_;
            const DecoderWeights &w_;
            Hypothesis *now_, *next_;
            uint32_t now_count_, next_count_{0}, worst_{0};
            float best_next_{kNever};
            Trace *traces_;
            uint32_t trace_count_{0};
            bool speech_{false};
            Candidate tokens_[kMaxTokens];
            DecoderCounters &n_;
        };

        Partial Search::Append(Partial partial, const char *letters)
        {
            for (; *letters != '\0'; letters++)
            {
                const uint32_t code{Code(*letters)};
                if (partial.node != kNone)
                {
                    partial.node = lm_.Child(partial.node, code);
                }
                if (partial.extra != ExtraWords::kNone)
                {
                    partial.extra = extra_.Child(partial.extra, code);
                }
                partial.letters++;
                partial.hash = (partial.hash ^ code) * 16777619U + 1;
                n_.trie_steps++;
            }
            // Charge the best this word can still become, so that hypotheses in the middle of
            // a word compare fairly with others
            float ahead{-w_.lm * w_.extra};
            if (partial.extra == ExtraWords::kNone)
            {
                ahead = -w_.unknown - w_.unknown_letter * partial.letters;
            }
            if (partial.node != kNone)
            {
                ahead = std::max(ahead, -w_.lm * lm_.Best(partial.node) / 16.0f);
            }
            partial.ahead = ahead;
            return partial;
        }

        // Score of a complete word on top of what Append() charged
        float Search::EndWord(const Partial &partial, const uint32_t previous, uint32_t *word)
        {
            const uint32_t id{partial.node != kNone ? lm_.Word(partial.node) : kNone};
            float score{-w_.unknown - w_.unknown_letter * partial.letters};
            if (partial.extra != ExtraWords::kNone && extra_.IsWord(partial.extra))
            {
                score = -w_.lm * w_.extra;
            }
            if (id != kNone)
            {
                n_.lm_lookups++;
                score = std::max(score, -w_.lm * lm_.Cost(previous, id) / 16.0f);
            }
            *word = id;
            return score + w_.word - partial.ahead;
        }

        // Fills tokens_ with the best tokens, best first
        uint32_t Search::PickTokens(const float *logits, const float best)
        {
            const uint32_t limit{std::min(w_.max_tokens, kMaxTokens)};
            uint32_t count{0};
            float threshold{best - w_.token};
            for (uint32_t t = 0; t < kBlankToken; t++)
            {
                const float score{logits[t]};
                if (score <= threshold)
                {
                    continue;
                }
                uint32_t i{count < limit ? count++ : limit - 1};
                for (; i > 0 && tokens_[i - 1].score < score; i--)
                {
                    tokens_[i].token = tokens_[i - 1].token;
                    tokens_[i].score = tokens_[i - 1].score;
                }
                tokens_[i].token = t;
                tokens_[i].score = score;
                if (count == limit)
                {
                    threshold = std::max(threshold, tokens_[limit - 1].score);
                }
            }
            uint32_t kept{0};
            for (uint32_t i = 0; i < count; i++)
            {
                Candidate c{tokens_[i]};
                const char *piece{Piece(c.token)};
                c.starts_word = piece[0] == ' ';
                piece += c.starts_word;
                if (std::strspn(piece, "abcdefghijklmnopqrstuvwxyz'") != std::strlen(piece))
                {
                    continue; // punctuation and the mark for unknown characters
                }
                c.score -= best;
                if (c.starts_word)
                {
                    c.partial = Append(Start(), piece);
                }
                tokens_[kept++] = c;
            }
            return kept;
        }

        void Search::Insert(const Hypothesis &h)
        {
            const float score{h.Score()};
            if (score < best_next_ - w_.beam || (next_count_ == w_.max_beam && score <= next_[worst_].Score()))
            {
                return;
            }
            best_next_ = std::max(best_next_, score);
            uint32_t slot{0};
            while (slot < next_count_ && (next_[slot].partial.hash != h.partial.hash || next_[slot].token != h.token ||
                                          next_[slot].previous != h.previous || next_[slot].partial.letters != h.partial.letters))
            {
                slot++;
            }
            if (slot < next_count_)
            {
                Hypothesis &other{next_[slot]};
                n_.merges++;
                if (other.text == h.text)
                {
                    // Two ways to write the same text
                    const float blank{LogAdd(other.blank, h.blank)}, letter{LogAdd(other.letter, h.letter)};
                    if (score > other.Score())
                    {
                        other = h;
                    }
                    other.blank = blank;
                    other.letter = letter;
                }
                else if (score > other.Score())
                {
                    other = h;
                }
            }
            else
            {
                slot = next_count_ < w_.max_beam ? next_count_++ : worst_;
                next_[slot] = h;
            }
            if (next_count_ == w_.max_beam)
            {
                worst_ = 0;
                for (uint32_t i = 1; i < next_count_; i++)
                {
                    if (next_[i].Score() < next_[worst_].Score())
                    {
                        worst_ = i;
                    }
                }
            }
        }

        void Search::Frame(const float *logits)
        {
            // All paths have the same number of frames, so the scores need no normalising
            float best{logits[0]};
            for (uint32_t t = 1; t < kColumns; t++)
            {
                best = std::max(best, logits[t]);
            }
            speech_ = speech_ || best > logits[kBlankToken];
            const float blank{logits[kBlankToken] - best - w_.blank};
            const uint32_t count{PickTokens(logits, best)};

            next_count_ = 0;
            best_next_ = kNever;
            for (uint32_t i = 0; i < now_count_; i++)
            {
                Hypothesis h{now_[i]};
                const float total{LogAdd(h.blank, h.letter)};
                h.blank = total + blank;
                h.letter = h.token != kBlankToken ? now_[i].letter + logits[h.token] - best : kNever;
                Insert(h);
            }
            for (uint32_t i = 0; i < now_count_; i++)
            {
                const Hypothesis &from{now_[i]};
                const float total{LogAdd(from.blank, from.letter)};
                const float limit{best_next_ - w_.beam};
                bool ended{false};
                uint32_t word{kNone};
                float end_score{0.0f};
                for (uint32_t k = 0; k < count; k++)
                {
                    const Candidate &c{tokens_[k]};
                    const float base{(c.token == from.token ? from.blank : total) + c.score};
                    // The word bonus is the most a step can gain
                    if (base + w_.word + w_.unknown < limit)
                    {
                        continue;
                    }
                    Hypothesis h;
                    if (c.starts_word && from.partial.letters > 0)
                    {
                        if (!ended)
                        {
                            end_score = EndWord(from.partial, from.previous, &word);
                            ended = true;
                        }
                        h.partial = c.partial;
                        h.previous = word;
                        h.text = (from.text ^ 31) * 16777619U + 1;
                        h.letter = base + end_score + c.partial.ahead;
                    }
                    else if (c.starts_word)
                    {
                        if (from.token != kBlankToken)
                        {
                            continue; // a second space
                        }
                        h.partial = c.partial;
                        h.previous = from.previous;
                        h.text = from.text;
                        h.letter = base + c.partial.ahead;
                    }
                    else
                    {
                        h.partial = Append(from.partial, Piece(c.token));
                        h.previous = from.previous;
                        h.text = from.text;
                        h.letter = base + h.partial.ahead - from.partial.ahead;
                    }
                    for (const char *p = Piece(c.token) + c.starts_word; *p != '\0'; p++)
                    {
                        h.text = (h.text ^ Code(*p)) * 16777619U + 1;
                    }
                    n_.extensions++;
                    h.blank = kNever;
                    h.token = c.token;
                    h.fresh = true;
                    h.trace = from.trace;
                    Insert(h);
                }
            }
            for (uint32_t i = 0; i < next_count_; i++)
            {
                if (next_[i].fresh)
                {
                    traces_[trace_count_] = Trace{next_[i].trace, static_cast<uint16_t>(next_[i].token)};
                    next_[i].trace = trace_count_++;
                    next_[i].fresh = false;
                }
            }
            std::swap(now_, next_);
            now_count_ = next_count_;
            std::sort(now_, now_ + now_count_, [](const Hypothesis &a, const Hypothesis &b) { return a.Score() > b.Score(); });
        }

        uint16_t Search::Finish(void)
        {
            float best{kNever};
            uint16_t trace{kNoTrace};
            for (uint32_t i = 0; i < now_count_; i++)
            {
                const Hypothesis &h{now_[i]};
                uint32_t word{h.previous};
                uint16_t last{h.trace};
                float score{LogAdd(h.blank, h.letter)};
                if (h.partial.letters > 0)
                {
                    score += EndWord(h.partial, h.previous, &word);
                }
                else if (last != kNoTrace)
                {
                    last = traces_[last].parent; // a space that no word followed
                }
                score -= w_.lm * lm_.Cost(word, lm_.Boundary()) / 16.0f;
                if (score > best)
                {
                    best = score;
                    trace = last;
                }
            }
            return trace;
        }

    } // namespace

    bool ExtraWords::Add(const char *words)
    {
        bool all{true};
        if (words == nullptr)
        {
            return true;
        }
        if (count_ == 0)
        {
            nodes_[count_++] = Node{};
        }
        while (*words != '\0')
        {
            const size_t length{std::strcspn(words, " ,")};
            uint32_t node{0};
            // Enough room and only letters, so that no half words stay behind
            bool valid{length > 0 && count_ + length <= kMaxNodes};
            for (size_t i = 0; valid && i < length; i++)
            {
                valid = Code(words[i] >= 'A' && words[i] <= 'Z' ? words[i] + 32 : words[i]) != 0;
            }
            for (size_t i = 0; valid && i < length; i++)
            {
                const uint32_t code{Code(words[i] >= 'A' && words[i] <= 'Z' ? words[i] + 32 : words[i])};
                uint32_t child{Child(node, code)};
                if (child == kNone)
                {
                    child = count_++;
                    nodes_[child] = Node{static_cast<uint8_t>(code), false, 0, nodes_[node].child};
                    nodes_[node].child = child;
                }
                node = child;
            }
            nodes_[node].word = nodes_[node].word || valid;
            all = all && (valid || length == 0);
            words += length + (words[length] != '\0');
        }
        return all;
    }

    uint32_t ExtraWords::Child(const uint32_t node, const uint32_t code) const
    {
        for (uint32_t i = nodes_[node].child; i != 0; i = nodes_[i].sibling)
        {
            if (nodes_[i].code == code)
            {
                return i;
            }
        }
        return kNone;
    }

    int32_t BeamDecode(const float *logits, const uint32_t rows, const LanguageModel &lm, const ExtraWords &extra,
                       const DecoderWeights &weights, char *buffer, const size_t buffer_size, DecoderCounters *counters)
    {
        buffer[0] = '\0';
        DecoderCounters unused;
        DecoderCounters &n{counters != nullptr ? *counters : unused};
        n = DecoderCounters{};
        const uint32_t beam{weights.max_beam};
        // Each frame adds one trace per hypothesis at most, numbered with 16 bits
        if (beam == 0 || beam > kMaxBeam || rows * beam >= kNoTrace)
        {
            return -1;
        }
        // The first is used all the time, so it goes to internal RAM if there is any left
        const Memory search_memory(tlib::heap::Type::SRAM, sizeof(Search) + 2 * beam * sizeof(Hypothesis));
        const Memory trace_memory(tlib::heap::Type::PSRAM, (rows * beam + 1) * sizeof(Trace));
        if (search_memory.data == nullptr || trace_memory.data == nullptr)
        {
            return -1;
        }
        auto *const hypotheses = reinterpret_cast<Hypothesis *>(static_cast<uint8_t *>(search_memory.data) + sizeof(Search));
        auto *const traces = static_cast<Trace *>(trace_memory.data);
        Search &search{*new (search_memory.data) Search(lm, extra, weights, hypotheses, traces, n)};
        for (uint32_t i = 0; i < rows; i++)
        {
            search.Frame(logits + i * kColumns);
        }

        if (!search.Speech())
        {
            return 0;
        }

        // Turn the chain around, then write it
        uint16_t next{kNoTrace};
        for (uint16_t i = search.Finish(); i != kNoTrace;)
        {
            const uint16_t parent{traces[i].parent};
            traces[i].parent = next;
            next = i;
            i = parent;
        }
        size_t length{0}, required{0};
        bool full{false};
        for (uint16_t i = next; i != kNoTrace; i = traces[i].parent)
        {
            conformer::Write(traces[i].token, buffer, buffer_size, length, required, full);
        }
        return required;
    }

} // namespace speech
