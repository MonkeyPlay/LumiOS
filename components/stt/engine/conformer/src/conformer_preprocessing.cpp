// Modified for LumiOS, see conformer_preprocessing.h
#include "conformer_preprocessing.h"

#include <cmath>
#include <utility>

#include <stt_engine_config.h>

#include <tlib_flash.h>
#include <tlib_ops.h>

#include <conformer_tensor_ids.h>

namespace conformer
{

    Preprocessor::Preprocessor(const float gain)
    {
        static_assert(kHalf == 256, "bit_reverse_ is 8 bit");
        for (uint32_t i = 0; i < kNFFT; i++)
        {
            const float tmp = std::sin(static_cast<float>(M_PI) * i / (kNFFT - 1));
            window_[i] = gain * tmp * tmp / 32767.0f;
        }
        for (uint32_t i = 0; i < kHalf; i++)
        {
            cos_[i] = std::cos(2.0f * static_cast<float>(M_PI) * i / kNFFT);
            sin_[i] = std::sin(2.0f * static_cast<float>(M_PI) * i / kNFFT);
            uint8_t reversed{0};
            for (uint32_t bit = 0; bit < 8; bit++)
            {
                reversed |= ((i >> bit) & 1) << (7 - bit);
            }
            bit_reverse_[i] = reversed;
        }
    }

    void Preprocessor::PowerSpectrum(float *y_data)
    {
        // The kNFFT real samples are taken as kHalf complex ones. Radix 2, in place.
        for (uint32_t i = 0; i < kHalf; i++)
        {
            const uint32_t j{bit_reverse_[i]};
            if (i < j)
            {
                std::swap(fft_[2 * i], fft_[2 * j]);
                std::swap(fft_[2 * i + 1], fft_[2 * j + 1]);
            }
        }
        for (uint32_t len = 1; len < kHalf; len *= 2)
        {
            const uint32_t step{kHalf / len}; // of the kNFFT-point twiddle table
            for (uint32_t k = 0; k < len; k++)
            {
                const float wr{cos_[k * step]}, wi{-sin_[k * step]};
                for (uint32_t i = k; i < kHalf; i += 2 * len)
                {
                    float *const p{fft_ + 2 * i}, *const q{fft_ + 2 * (i + len)};
                    const float tr{q[0] * wr - q[1] * wi}, ti{q[0] * wi + q[1] * wr};
                    q[0] = p[0] - tr;
                    q[1] = p[1] - ti;
                    p[0] += tr;
                    p[1] += ti;
                }
            }
        }
        // Separate the spectra of the even and the odd samples and combine them
        y_data[0] = (fft_[0] + fft_[1]) * (fft_[0] + fft_[1]);
        for (uint32_t i = 1; i < kHalf; i++)
        {
            const float *const p{fft_ + 2 * i}, *const q{fft_ + 2 * (kHalf - i)};
            const float er{0.5f * (p[0] + q[0])}, ei{0.5f * (p[1] - q[1])};
            const float odd_r{0.5f * (p[1] + q[1])}, odd_i{-0.5f * (p[0] - q[0])};
            const float re{er + odd_r * cos_[i] + odd_i * sin_[i]};
            const float im{ei + odd_i * cos_[i] - odd_r * sin_[i]};
            y_data[i] = re * re + im * im;
        }
    }

    tlib::Tensor<float> Preprocessor::Forward(const tlib::TensorView<int16_t> &x, const uint32_t valid_samples)
    {
        assert(x.Dim() == 1);
        assert(valid_samples <= x.Numel());
        assert(valid_samples >= kNFFT);

        const uint32_t n_frames = 1 + (valid_samples - kNFFT) / kHopLength;
        const uint32_t n_freq = kNFFT / 2;
        assert(n_frames > 0);

        const int16_t *x_data{x.DataImm()};
        tlib::Tensor<float> spec({n_frames, n_freq}, false, 0);

        // compute STFT
        for (uint32_t i = 0; i < n_frames; i++)
        {
            const int16_t *const frame{x_data + i * kHopLength};
            for (uint32_t j = 0; j < kNFFT; j++)
            {
                fft_[j] = static_cast<float>(frame[j]) * window_[j];
            }
            PowerSpectrum(spec.Data() + i * n_freq);
        }

        // apply mel filter banks
        {
            auto mel_filters = tlib::flash::MapTensor<float>(TensorID::MEL_FILTER_FLOAT32);
            spec = tlib::ops::linear(spec, mel_filters);
        }

        // log + normalization
        {
            const auto n_mel{spec.Shape(1)};
            auto mel_mean = tlib::flash::LoadTensor<float>(TensorID::MEL_MEAN_FLOAT32, tlib::heap::Type::SRAM);
            auto mel_std = tlib::flash::LoadTensor<float>(TensorID::MEL_STD_FLOAT32, tlib::heap::Type::SRAM);
            assert(mel_mean.Dim() == 1);
            assert(mel_std.Dim() == 1);
            assert(n_mel == mel_mean.Shape(0));
            assert(n_mel == mel_std.Shape(0));

            const float *mel_mean_data{mel_mean.DataImm()}, *mel_std_data{mel_std.DataImm()};
            float *mel_data{spec.Data()};

            // 2**-24
            static constexpr const float kZeroGuard{5.960464477539063e-08};

            for (uint32_t r = 0; r < n_frames; r++)
            {
                for (uint32_t c = 0; c < n_mel; c++)
                {
                    mel_data[c] = (std::log(mel_data[c] + kZeroGuard) - mel_mean_data[c]) / mel_std_data[c];
                }
                mel_data += n_mel;
            }
        }

        return spec;
    }

} // conformer
