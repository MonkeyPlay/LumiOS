// Tests of the beam search with made-up scores instead of the model.   decoder_test
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <conformer_tokenizer.h>
#include <tlib_heap.h>

#include "stt_decoder.h"
#include "stt_lm_data.h"

using namespace speech;
using conformer::kBlankToken;

static int g_failures{0};

#define CHECK(condition)                                                     \
    do                                                                       \
    {                                                                        \
        if (!(condition))                                                    \
        {                                                                    \
            printf("FAILED line %d: %s\n", __LINE__, #condition);            \
            g_failures++;                                                    \
        }                                                                    \
    } while (0)

static constexpr uint32_t kColumns{kBlankToken + 1};
static constexpr float kFloor{-20.0f};
alignas(64) static uint8_t g_sram[32 * 1024], g_psram[256 * 1024];
static LanguageModel g_lm;
static const ExtraWords kNoWords{};

struct Scores
{
    std::vector<float> data;
    uint32_t Rows(void) const { return data.size() / kColumns; }
    void Frame(const uint32_t token, const float probability = 0.9f)
    {
        data.resize(data.size() + kColumns, kFloor);
        float *const row{&data[data.size() - kColumns]};
        row[token] = std::log(probability);
        if (token != kBlankToken)
            row[kBlankToken] = std::log(0.05f);
    }
    // Another possible token in the last frame
    void Or(const uint32_t token, const float probability) { data[data.size() - kColumns + token] = std::log(probability); }
};

static uint32_t Token(const std::string &piece)
{
    for (uint32_t t = 0; t < kBlankToken; t++)
        if (piece == conformer::Piece(t))
            return t;
    printf("no token '%s'\n", piece.c_str());
    abort();
}

// Longest pieces first, with a blank after each
static Scores Say(const std::string &text)
{
    const std::string s{" " + text};
    Scores scores;
    scores.Frame(kBlankToken);
    for (size_t p = 0; p < s.size();)
    {
        uint32_t best{kBlankToken};
        size_t length{0};
        for (uint32_t t = 0; t < kBlankToken; t++)
        {
            const char *const piece{conformer::Piece(t)};
            if (std::strlen(piece) > length && s.compare(p, std::strlen(piece), piece) == 0)
            {
                best = t;
                length = std::strlen(piece);
            }
        }
        scores.Frame(best);
        scores.Frame(kBlankToken);
        p += length;
    }
    return scores;
}

static std::string Decode(const Scores &scores, const ExtraWords &extra = kNoWords, const DecoderWeights &weights = {})
{
    char text[512];
    const int32_t length{BeamDecode(scores.data.data(), scores.Rows(), g_lm, extra, weights, text, sizeof(text))};
    CHECK(length == static_cast<int32_t>(strlen(text)));
    return text;
}

static void TestLanguageModel(void)
{
    const size_t size{LanguageModelSize()};
    std::vector<uint32_t> copy(size / 4 + 1);
    memcpy(copy.data(), kLanguageModelData, size);
    const auto *data = reinterpret_cast<const uint8_t *>(copy.data());
    LanguageModel lm;
    CHECK(lm.Open(data, size));
    CHECK(!lm.Open(nullptr, size) && !lm.Open(data, 0) && !lm.Open(data, 47) && !lm.Open(data, size / 2));
    copy[0]++;
    CHECK(!lm.Open(data, size));

    // Words whose letters branch next to an apostrophe
    for (const char *word : {"i", "i'm", "in", "we", "we're", "went", "don't", "done", "you", "your", "you're", "the"})
    {
        uint32_t node{0};
        for (const char *p = word; *p != '\0' && node != LanguageModel::kNone; p++)
            node = g_lm.Child(node, *p == '\'' ? 27 : *p - 'a' + 1);
        CHECK(node != LanguageModel::kNone && g_lm.Word(node) != LanguageModel::kNone && g_lm.Word(node) < g_lm.Boundary());
    }
}

static void TestText(void)
{
    CHECK(Decode(Scores{}) == "");
    Scores silence;
    for (int i = 0; i < 50; i++)
        silence.Frame(kBlankToken);
    CHECK(Decode(silence) == "");
    // Something, but nothing ever beats the blank
    Scores noise{silence};
    noise.Or(Token(" the"), 0.5f);
    CHECK(Decode(noise) == "");

    CHECK(Decode(Say("the dog is happy")) == "the dog is happy");
    CHECK(Decode(Say("don't be sad")) == "don't be sad");
    CHECK(Decode(Say("the ball is all wet")) == "the ball is all wet"); // letters twice
    // Unknown words are possible when they are clear
    CHECK(Decode(Say("my name is zorbax")) == "my name is zorbax");
    CHECK(Decode(Say("zqxv")) == "zqxv");

    // Not clear: a real word wins against a slightly more likely jumble
    Scores scores{Say("the do")};
    scores.Frame(Token("w"), 0.5f);
    scores.Or(Token("g"), 0.3f);
    CHECK(Decode(scores) == "the dog");

    // No text starts, ends or continues with spare spaces
    Scores spaces;
    for (const char *piece : {" ", " the", " ", "d", "o", "g", " "})
    {
        spaces.Frame(Token(piece));
        spaces.Frame(kBlankToken);
    }
    const std::string text{Decode(spaces)};
    CHECK(text == "the dog");
}

static void TestExtraWords(void)
{
    // "zorbax" against "sorbax", both unknown, the second more likely
    Scores scores{Say("hello")};
    scores.Frame(Token(" "));
    scores.Frame(Token("s"), 0.6f);
    scores.Or(Token("z"), 0.3f);
    for (const char *piece : {"or", "b", "a", "x"})
        scores.Frame(Token(piece));
    static ExtraWords extra;
    extra.Clear();
    CHECK(extra.Add("Pip, zorbax"));
    CHECK(Decode(scores) == "hello sorbax");
    CHECK(Decode(scores, extra) == "hello zorbax");

    CHECK(extra.Add(nullptr) && extra.Add("") && extra.Add(" , "));
    CHECK(!extra.Add("r2d2 zoe") && !extra.Add("zo\xc3\xab"));
    CHECK(Decode(Say("zoe"), extra) == "zoe");
    // Runs out of room, without harm to the words already there
    std::string many;
    for (int i = 0; i < 400; i++)
        many += std::string{static_cast<char>('a' + i % 26), static_cast<char>('a' + i / 26), 'q', 'x'} + " ";
    CHECK(!extra.Add(many.c_str()));
    CHECK(!extra.Add(std::string(5000, 'a').c_str()));
    CHECK(Decode(scores, extra) == "hello zorbax");
}

static void TestLimits(void)
{
    const std::string sentence{"can we go to the big park"};
    const Scores scores{Say(sentence)};
    for (size_t size = 1; size <= sentence.size() + 2; size++)
    {
        std::vector<char> text(size + 1, '#');
        const int32_t length{BeamDecode(scores.data.data(), scores.Rows(), g_lm, kNoWords, {}, text.data(), size)};
        CHECK(length == static_cast<int32_t>(sentence.size()));
        CHECK(text[size] == '#' && strlen(text.data()) < size);
        CHECK(sentence.compare(0, strlen(text.data()), text.data()) == 0);
    }

    // The longest utterance, with a word in every frame
    Scores speech;
    for (int i = 0; i < 208; i++)
        speech.Frame(Token(i % 2 == 0 ? " the" : " and"));
    char small[1024];
    CHECK(BeamDecode(speech.data.data(), 208, g_lm, kNoWords, {}, small, sizeof(small)) == 208 * 4 - 1);

    // More frames than traces can be numbered, no memory, unusable weights
    std::vector<float> rows(3000 * kColumns, 0.0f);
    CHECK(BeamDecode(rows.data(), 3000, g_lm, kNoWords, {}, small, sizeof(small)) == -1 && small[0] == '\0');
    tlib::heap::Deinitialize();
    tlib::heap::Initialize(g_sram, 1024, g_psram, 2048);
    CHECK(BeamDecode(scores.data.data(), scores.Rows(), g_lm, kNoWords, {}, small, sizeof(small)) == -1);
    tlib::heap::Deinitialize();
    tlib::heap::Initialize(g_sram, sizeof(g_sram), g_psram, sizeof(g_psram));
    DecoderWeights weights;
    weights.max_beam = 0;
    CHECK(BeamDecode(scores.data.data(), scores.Rows(), g_lm, kNoWords, weights, small, sizeof(small)) == -1);
    weights.max_beam = kMaxBeam + 1;
    CHECK(BeamDecode(scores.data.data(), scores.Rows(), g_lm, kNoWords, weights, small, sizeof(small)) == -1);
    for (const uint32_t beam : {1U, 2U, kMaxBeam})
    {
        weights = {};
        weights.max_beam = beam;
        weights.max_tokens = 100; // more than there is room for
        CHECK(Decode(scores, kNoWords, weights) == sentence);
    }
}

// Whatever the scores are, nothing goes out of bounds and the text is clean
static void TestRandomScores(void)
{
    static ExtraWords extra;
    extra.Clear();
    CHECK(extra.Add("pip lumi capybara"));
    for (int n = 0; n < 150; n++)
    {
        Scores scores;
        scores.data.resize((1 + rand() % 208) * kColumns);
        const float spread{0.5f + rand() % 20};
        for (float &v : scores.data)
            v = spread * std::log((rand() % 10000 + 1) / 10001.0f);
        char text[2048];
        const size_t size{1 + rand() % sizeof(text)};
        CHECK(BeamDecode(scores.data.data(), scores.Rows(), g_lm, extra, {}, text, size) >= 0);
        CHECK(strlen(text) < size && strspn(text, "abcdefghijklmnopqrstuvwxyz' ") == strlen(text));
        CHECK(strstr(text, "  ") == nullptr);
    }
}

static void TestWipe(void)
{
    // The heap only leaves its own small headers behind
    const Scores scores{Say("this is a secret")};
    tlib::heap::Deinitialize();
    memset(g_sram, 0, sizeof(g_sram));
    memset(g_psram, 0, sizeof(g_psram));
    tlib::heap::Initialize(g_sram, sizeof(g_sram), g_psram, sizeof(g_psram));
    CHECK(Decode(scores) == "this is a secret");
    size_t left{0};
    for (const uint8_t b : g_sram)
        left += b != 0;
    for (const uint8_t b : g_psram)
        left += b != 0;
    printf("%zu bytes not wiped, %zu used\n", left, tlib::heap::MaxUsage(tlib::heap::Type::SRAM));
    CHECK(left < 128);
}

int main()
{
    tlib::heap::Initialize(g_sram, sizeof(g_sram), g_psram, sizeof(g_psram));
    CHECK(g_lm.Open(kLanguageModelData, LanguageModelSize()));
    TestLanguageModel();
    TestText();
    TestExtraWords();
    TestLimits();
    TestRandomScores();
    TestWipe();
    printf(g_failures == 0 ? "DECODER PASSED\n" : "%d FAILED\n", g_failures);
    return g_failures != 0;
}
