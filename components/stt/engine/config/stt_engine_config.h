// Engine constants. Values are upstream's (libs/config/inc_*/config.h); microphone,
// LED, voice activity and task settings were dropped, chunk overlap was added.
#ifndef STT_ENGINE_CONFIG_H_
#define STT_ENGINE_CONFIG_H_

#include <cstddef>
#include <cstdint>

inline constexpr const uint32_t kSamplingRate{16'000U};
// Size of the fourier transform
inline constexpr const uint16_t kNFFT{512};
// Window length for the input of the fourier transform
inline constexpr const uint16_t kWinLength{512};
// Hop length for the short-time fourier transform
inline constexpr const uint16_t kHopLength{160};
// Audio samples by which the preprocessor advances per chunk (360 ms)
inline constexpr const uint32_t kChunkSize{160 * 36};
// Samples of the next chunk needed to complete the last window of this one. Upstream
// uses no overlap, which drops 3 of every 36 spectrogram frames.
inline constexpr const uint32_t kChunkOverlap{kWinLength - kHopLength};
// Spectrogram frames and embedding rows per chunk
inline constexpr const uint32_t kChunkFrames{kChunkSize / kHopLength};
inline constexpr const uint32_t kChunkRows{kChunkFrames / 4};

// Max numbers of blocks per heap
inline constexpr const uint8_t kHeapMaxBlocks{64};
// Byte alignment of heap
inline constexpr const uint8_t kHeapAlignment{16};
// Max numbers of tensor dimensions in model file
inline constexpr const uint8_t kFlashTensorMaxDims{4};
// Tensor data byte alignment in model file
inline constexpr const uint8_t kFlashTensorAlignment{16};
// Size of meta data partition in model file (in bytes)
inline constexpr const uint32_t kFlashMetaPartitionSize{64 * 1'024};

#endif
