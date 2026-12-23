// Modified for LumiOS: unfolding without divisions, and tile by tile for the second overload.
#include "tlib_conv2d.h"

#include <cassert>

#include <tlib_heap.h>
#include <tlib_linear.h>
#include <tlib_linear_impl.h>
#include <tlib_tile.h>
#include <tlib_transpose.h>

namespace tlib::ops
{

    namespace
    {

        struct Unfold
        {
            const int8_t *x;
            int32_t h, w; /*!< Input height and width */
            uint32_t channels;
            uint8_t kh, kw, sh, sw, ph, pw, dh, dw;
            uint32_t oh, ow; /*!< Output height and width */
        };

        // Writes the unfolded input rows [begin, end), channels * kh * kw values each
        void UnfoldRows(const void *context, int8_t *y, const uint32_t begin, const uint32_t end)
        {
            const auto &u{*static_cast<const Unfold *>(context)};
            for (uint32_t r = begin; r < end; r++)
            {
                const int32_t h_base = static_cast<int32_t>(r / u.ow) * u.sh - u.ph;
                const int32_t w_base = static_cast<int32_t>(r % u.ow) * u.sw - u.pw;
                const int8_t *channel{u.x};
                for (uint32_t c = 0; c < u.channels; c++)
                {
                    for (int32_t ki = 0; ki < u.kh; ki++)
                    {
                        const int32_t h_src{h_base + u.dh * ki};
                        const bool row_valid{h_src >= 0 && h_src < u.h};
                        for (int32_t kj = 0; kj < u.kw; kj++)
                        {
                            const int32_t w_src{w_base + u.dw * kj};
                            *y++ = row_valid && w_src >= 0 && w_src < u.w ? channel[h_src * u.w + w_src] : 0;
                        }
                    }
                    channel += u.h * u.w;
                }
            }
        }

        void ReluLeft(const int8_t *a, const int8_t *b, const int32_t *, int8_t *y, uint32_t k, uint32_t n, uint32_t m, uint8_t lshift)
        {
            impl::linear_relu_impl_lshift(a, b, y, k, n, m, lshift);
        }
        void ReluRight(const int8_t *a, const int8_t *b, const int32_t *, int8_t *y, uint32_t k, uint32_t n, uint32_t m, uint8_t rshift)
        {
            impl::linear_relu_impl_rshift(a, b, y, k, n, m, rshift);
        }

    } // namespace

    Tensor<int8_t> conv2d_relu(const TensorView<int8_t> &x, const TensorView<int8_t> &w, const TensorView<int32_t> &b,
                               const uint8_t oc, const uint8_t kh, const uint8_t kw, const uint8_t sh, const uint8_t sw,
                               const uint8_t ph, const uint8_t pw, const uint8_t dh, const uint8_t dw, const uint8_t y_shift)
    {

        // Get input and output height and width
        const uint32_t ih = x.Shape(1);
        const uint32_t iw = x.Shape(2);
        const uint32_t oh = (ih + 2 * ph - dh * (kh - 1) - 1) / sh + 1;
        const uint32_t ow = (iw + 2 * pw - dw * (kw - 1) - 1) / sw + 1;

        // Unfold input tensor
        const Unfold u{x.DataImm(), static_cast<int32_t>(ih), static_cast<int32_t>(iw), x.Shape(0), kh, kw, sh, sw, ph, pw, dh, dw, oh, ow};
        Tensor<int8_t> x_unfolded({oh * ow, x.Shape(0) * kh * kw}, x.Quantized(), x.Shift());
        UnfoldRows(&u, x_unfolded.Data(), 0, oh * ow);

        // Calculate transposed convolution result
        auto y_T = linear_relu(x_unfolded, w, b, y_shift);

        // Transpose result
        auto y = transpose(y_T, 0, 1);

        // View result with correct shape
        y.View({oc, oh, ow});

        return y;
    }

    Tensor<int8_t> conv2d_relu(const TensorView<int8_t> &x, const TensorView<int8_t> &w,
                               const uint8_t oc, const uint8_t kh, const uint8_t kw, const uint8_t sh, const uint8_t sw,
                               const uint8_t ph, const uint8_t pw, const uint8_t dh, const uint8_t dw, const uint8_t y_shift)
    {

        // Get input and output height and width
        const uint32_t ih = x.Shape(1);
        const uint32_t iw = x.Shape(2);
        const uint32_t oh = (ih + 2 * ph - dh * (kh - 1) - 1) / sh + 1;
        const uint32_t ow = (iw + 2 * pw - dw * (kw - 1) - 1) / sw + 1;

        // The unfolded input is the right operand, [oh*ow, ic*kh*kw]. It is far too large
        // for SRAM (253 KB per chunk upstream), so it is produced tile by tile.
        const Unfold u{x.DataImm(), static_cast<int32_t>(ih), static_cast<int32_t>(iw), x.Shape(0), kh, kw, sh, sw, ph, pw, dh, dw, oh, ow};
        const int32_t shift_diff{y_shift - (x.Shift() + w.Shift())};
        Tensor<int8_t> y({oc, oh * ow}, true, y_shift);
        assert(w.Shape(1) == x.Shape(0) * kh * kw);
        Run(TiledProduct<int8_t, int8_t>{
            .kernel = shift_diff < 0 ? ReluRight : ReluLeft,
            .a = w.DataImm(),
            .load = UnfoldRows,
            .load_context = &u,
            .y = y.Data(),
            .k = w.Shape(1),
            .n = oc,
            .m = oh * ow,
            .shift = static_cast<uint8_t>(shift_diff < 0 ? -shift_diff : shift_diff)});

        // View result with correct shape
        y.View({oc, oh, ow});

        return y;
    }

} // tlib::ops
