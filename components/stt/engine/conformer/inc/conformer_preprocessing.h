// Modified for LumiOS: own FFT instead of esp-dsp (device) and a direct DFT (host), so both
// run the same code; no heap use.
#ifndef CONFORMER_PREPROCESSING_H_
#define CONFORMER_PREPROCESSING_H_

#include <cmath>
#include <cassert>
#include <cstdint>


#include <stt_engine_config.h>
#include <tlib_tensor.h>

namespace conformer
{

    /**
     * Preprocessor for the conformer. Calculates the normalized log-mel spectrogram from an input audio.
     */
    class Preprocessor
    {
    public:
        /**
         * Computes the window and the FFT tables.
         *
         * @param   gain    Factor applied to the audio
         */
        explicit Preprocessor(const float gain = 1.0f);

        /**
         * Delete move and copy constructors/assignments
         */
        Preprocessor(const Preprocessor &) = delete;
        Preprocessor(const Preprocessor &&) = delete;
        Preprocessor &operator=(const Preprocessor &) = delete;
        Preprocessor &&operator=(const Preprocessor &&) = delete;

        /**
         * Performs a short-time fourier transform (STFT) and returns the squared
         * magnitude of the complex-valued result.
         *
         * @param   x               [n] int16_t tensor, input audio signal
         * @param   valid_samples   The number of valid samples in the input audio signal
         *
         * @returns [m, kNFFT/2] float tensor, containing the squared STFT magnitudes
         */
        tlib::Tensor<float> Forward(const tlib::TensorView<int16_t> &x, const uint32_t valid_samples);

    private:
        /**
         * Squared magnitudes of bins 0..kNFFT/2-1 of the FFT over fft_, which holds the
         * windowed samples and is overwritten.
         */
        void PowerSpectrum(float *y_data);

        static constexpr uint32_t kHalf{kNFFT / 2}; /*!< Size of the complex FFT */

        float window_[kNFFT];      /*!< Hann window, scaled from int16_t to [-1, 1] */
        float cos_[kHalf];         /*!< cos(2*pi*i/kNFFT) */
        float sin_[kHalf];         /*!< sin(2*pi*i/kNFFT) */
        uint8_t bit_reverse_[kHalf];
        float fft_[kNFFT];
    };

} // conformer

#endif
