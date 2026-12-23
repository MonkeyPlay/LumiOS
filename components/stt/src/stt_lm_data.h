// stt_lm.bin, linked into the program
#pragma once

#include <cstddef>
#include <cstdint>

extern "C" const uint8_t kLanguageModelData[] asm("stt_lm_data");
extern "C" const uint8_t kLanguageModelEnd[] asm("stt_lm_end");

inline size_t LanguageModelSize(void) { return kLanguageModelEnd - kLanguageModelData; }
