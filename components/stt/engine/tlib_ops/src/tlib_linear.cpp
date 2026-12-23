// Modified for LumiOS: every product goes through the tiled Run() of tlib_tile.h.
#include "tlib_linear.h"

#include <cmath>
#include <numeric>
#include <algorithm>

#include <tlib_linear_impl.h>
#include <tlib_tile.h>

namespace tlib::ops
{

    namespace
    {

        // Adapters from the kernels' signatures to KernelFn
        void ReluB(const int8_t *a, const int8_t *b, const int32_t *c, int8_t *y, uint32_t k, uint32_t n, uint32_t m, uint8_t lshift)
        {
            impl::linear_b_relu_impl_lshift(a, b, c, y, k, n, m, lshift);
        }
        void ReluBRight(const int8_t *a, const int8_t *b, const int32_t *c, int8_t *y, uint32_t k, uint32_t n, uint32_t m, uint8_t rshift)
        {
            impl::linear_b_relu_impl_rshift(a, b, c, y, k, n, m, rshift);
        }
        void DeqB(const int8_t *a, const int8_t *b, const int32_t *c, float *y, uint32_t k, uint32_t n, uint32_t m, uint8_t shift)
        {
            impl::linear_b_deq_impl(a, b, c, y, k, n, m, shift);
        }
        void Deq(const int8_t *a, const int8_t *b, const int32_t *, float *y, uint32_t k, uint32_t n, uint32_t m, uint8_t shift)
        {
            impl::linear_deq_impl(a, b, y, k, n, m, shift);
        }
        void Float(const float *a, const float *b, const int32_t *, float *y, uint32_t k, uint32_t n, uint32_t m, uint8_t)
        {
            impl::linear_impl(a, b, y, k, n, m);
        }

    } // namespace

    template <typename dtype>
    constexpr bool ValidateDimensions(const TensorView<dtype> &x, const TensorView<dtype> &w)
    {
        if (x.Dim() != 2 || w.Dim() != 2)
            return false;
        if (x.Shape(1) != w.Shape(1))
            return false;
        return true;
    }

    template <typename dtype1, typename dtype2>
    constexpr bool ValidateDimensions(const TensorView<dtype1> &x, const TensorView<dtype1> &w, const TensorView<dtype2> &b)
    {
        if (!ValidateDimensions(x, w))
            return false;
        if (b.Dim() != 1 || b.Shape(0) != w.Shape(0))
            return false;
        return true;
    }

    Tensor<int8_t> linear_relu(const TensorView<int8_t> &x, const TensorView<int8_t> &w, const TensorView<int32_t> &b, const uint8_t y_shift)
    {
        assert(ValidateDimensions(x, w, b));

        assert(x.Quantized());
        assert(w.Quantized());
        assert(b.Quantized());

        const auto y_rows = x.Shape(0);
        const auto y_cols = w.Shape(0);
        const auto n_inner = x.Shape(1);

        Tensor<int8_t> y({y_rows, y_cols}, true, y_shift);

        const int8_t shift_diff = (int8_t)y_shift - (int8_t)b.Shift();

        Run(TiledProduct<int8_t, int8_t>{
            .kernel = shift_diff < 0 ? ReluBRight : ReluB,
            .a = x.DataImm(),
            .b = w.DataImm(),
            .c = b.DataImm(),
            .y = y.Data(),
            .k = n_inner,
            .n = y_rows,
            .m = y_cols,
            .shift = static_cast<uint8_t>(shift_diff < 0 ? -shift_diff : shift_diff)});

        return y;
    }

    Tensor<float> linear_deq(const TensorView<int8_t> &x, const TensorView<int8_t> &w, const TensorView<int32_t> &b)
    {
        assert(ValidateDimensions(x, w, b));

        assert(x.Quantized());
        assert(w.Quantized());
        assert(b.Quantized());

        const auto y_rows = x.Shape(0);
        const auto y_cols = w.Shape(0);
        const auto n_inner = x.Shape(1);

        Tensor<float> y({y_rows, y_cols}, false, 0);

        const uint8_t shift = b.Shift();

        Run(TiledProduct<int8_t, float>{
            .kernel = DeqB,
            .a = x.DataImm(),
            .b = w.DataImm(),
            .c = b.DataImm(),
            .y = y.Data(),
            .k = n_inner,
            .n = y_rows,
            .m = y_cols,
            .shift = shift});

        return y;
    }

    Tensor<float> linear_deq(const TensorView<int8_t> &x, const TensorView<int8_t> &w)
    {
        assert(ValidateDimensions(x, w));

        assert(x.Quantized());
        assert(w.Quantized());

        const auto y_rows = x.Shape(0);
        const auto y_cols = w.Shape(0);
        const auto n_inner = x.Shape(1);

        Tensor<float> y({y_rows, y_cols}, false, 0);

        const uint8_t shift = x.Shift() + w.Shift();

        Run(TiledProduct<int8_t, float>{
            .kernel = Deq,
            .a = x.DataImm(),
            .b = w.DataImm(),
            .y = y.Data(),
            .k = n_inner,
            .n = y_rows,
            .m = y_cols,
            .shift = shift});

        return y;
    }

    Tensor<float> linear(const TensorView<float> &x, const TensorView<float> &w)
    {
        assert(ValidateDimensions(x, w));

        const auto y_rows = x.Shape(0);
        const auto y_cols = w.Shape(0);
        const auto n_inner = x.Shape(1);

        Tensor<float> y({y_rows, y_cols}, false, 0);

        Run(TiledProduct<float, float>{
            .kernel = Float,
            .a = x.DataImm(),
            .b = w.DataImm(),
            .y = y.Data(),
            .k = n_inner,
            .n = y_rows,
            .m = y_cols});

        return y;
    }

} // tlib::ops
