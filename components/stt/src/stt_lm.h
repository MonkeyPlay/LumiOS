// The word list and language model in stt_lm.bin, made by tools/build_lm.py. All data is
// read in place, from flash on the toy.
//
// Offsets in bytes from the start, little endian:
//   0  "SLM1"
//   4  number of trie nodes, words N, bigrams
//   16 offsets of the 8 tables below
// Tables:
//   nodes    3 bytes each, breadth first, node 0 is the root:
//            bits 0-4 character (1-26 a-z, 27 '), 5 last sibling, 6 end of a word,
//            7-23 first child or 0
//   ranks    u16, number of word ends before node 16 * i. Words are numbered by node.
//   best     u8 per node, cost of the most frequent word below it
//   unigram  u8 per word and the end of the sentence (N)
//   backoff  u8 per word and the start of the sentence (N)
//   starts   u16, first bigram of each of these N + 1, and the end
//   targets  u16 per bigram, second word, ascending
//   bigram   u8 per bigram
// Costs are negative natural logarithms of probabilities in steps of 1/16.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace speech
{

    class LanguageModel
    {
    public:
        static constexpr uint32_t kNone{0xffffffff};

        // False if data is not a language model
        bool Open(const uint8_t *data, const size_t size)
        {
            uint32_t header[12];
            if (data == nullptr || size < sizeof(header) || reinterpret_cast<uintptr_t>(data) % 4 != 0)
            {
                return false;
            }
            std::memcpy(header, data, sizeof(header));
            n_nodes = header[1];
            n_words = header[2];
            const uint32_t n_bigrams{header[3]};
            if (std::memcmp(data, "SLM1", 4) != 0 || n_nodes == 0 || n_nodes >= 1U << 17 || n_words >= 0xffff ||
                n_bigrams >= 0x10000)
            {
                return false;
            }
            const uint32_t sizes[8]{n_nodes * 3, (n_nodes + 15) / 16 * 2, n_nodes, n_words + 1, n_words + 1,
                                    (n_words + 2) * 2, n_bigrams * 2, n_bigrams};
            for (int i = 0; i < 8; i++)
            {
                if (header[4 + i] % 4 != 0 || header[4 + i] > size || sizes[i] > size - header[4 + i])
                {
                    return false;
                }
            }
            nodes_ = data + header[4];
            ranks_ = reinterpret_cast<const uint16_t *>(data + header[5]);
            best_ = data + header[6];
            unigram_ = data + header[7];
            backoff_ = data + header[8];
            starts_ = reinterpret_cast<const uint16_t *>(data + header[9]);
            targets_ = reinterpret_cast<const uint16_t *>(data + header[10]);
            bigram_ = data + header[11];
            return true;
        }

        // Child of a node for a character code, or kNone
        uint32_t Child(const uint32_t node, const uint32_t code) const
        {
            uint32_t i{Node(node) >> 7};
            if (i == 0)
            {
                return kNone;
            }
            while (true)
            {
                const uint32_t v{Node(i)};
                if ((v & 31) == code)
                {
                    return i;
                }
                if ((v & 32) != 0 || (v & 31) > code)
                {
                    return kNone;
                }
                i++;
            }
        }

        // Number of the word that ends at this node, or kNone
        uint32_t Word(const uint32_t node) const
        {
            if ((Node(node) & 64) == 0)
            {
                return kNone;
            }
            uint32_t word{ranks_[node / 16]};
            for (uint32_t i = node / 16 * 16; i < node; i++)
            {
                word += nodes_[3 * i] >> 6 & 1;
            }
            return word;
        }

        // Cost of the most likely word that starts like this
        uint32_t Best(const uint32_t node) const { return best_[node]; }

        // Cost of a word after another. Both can be Boundary(); previous can be kNone.
        uint32_t Cost(const uint32_t previous, const uint32_t word) const
        {
            if (previous == kNone)
            {
                return unigram_[word];
            }
            uint32_t low{starts_[previous]}, high{starts_[previous + 1]};
            const uint32_t end{high};
            while (low < high)
            {
                const uint32_t middle{(low + high) / 2};
                targets_[middle] < word ? low = middle + 1 : high = middle;
            }
            return low < end && targets_[low] == word ? bigram_[low] : backoff_[previous] + unigram_[word];
        }

        // Stands for the start of a sentence before a word, and for its end after one
        uint32_t Boundary(void) const { return n_words; }

    private:
        uint32_t Node(const uint32_t i) const
        {
            const uint8_t *const p{nodes_ + 3 * i};
            return p[0] | p[1] << 8 | p[2] << 16;
        }

        uint32_t n_nodes{0}, n_words{0};
        const uint8_t *nodes_, *best_, *unigram_, *backoff_, *bigram_;
        const uint16_t *ranks_, *starts_, *targets_;
    };

} // namespace speech
