// Modified for LumiOS, see tlib_bmm.h
#include "tlib_bmm.h"

#include <cassert>

#include <tlib_linear_impl.h>
#include <tlib_tile.h>

namespace tlib::ops
{

    namespace
    {

        void Kernel(const float *a, const float *b, const int32_t *, float *y, uint32_t k, uint32_t n, uint32_t m, uint8_t)
        {
            impl::linear_impl(a, b, y, k, n, m);
        }

        void RunPages(const TensorView<float> &a, const TensorView<float> &b, float *y, const uint32_t m_out, const float *scale)
        {
            assert(a.Dim() == 3 && b.Dim() == 3);
            assert(a.Shape(0) == b.Shape(0));
            assert(a.Shape(2) == b.Shape(2));

            const uint32_t k{a.Shape(2)}, n{a.Shape(1)}, m{b.Shape(1)};
            for (uint32_t p = 0; p < a.Shape(0); p++)
            {
                Run(TiledProduct<float, float>{
                    .kernel = Kernel,
                    .a = a.DataImm() + p * n * k,
                    .b = b.DataImm() + p * m * k,
                    .y = y + p * n * (m_out != 0 ? m_out : m),
                    .k = k,
                    .n = n,
                    .m = m,
                    .m_out = m_out,
                    .accumulate_scale = scale});
            }
        }

    } // namespace

    Tensor<float> bmm(const TensorView<float> &a, const TensorView<float> &b)
    {
        Tensor<float> y({a.Shape(0), a.Shape(1), b.Shape(1)}, false, 0);
        RunPages(a, b, y.Data(), 0, nullptr);
        return y;
    }

    Tensor<float> bmm_relative_shift(const TensorView<float> &a, const TensorView<float> &b)
    {
        const uint32_t n{a.Shape(1)};
        assert(b.Shape(1) == 2 * n - 1);
        Tensor<float> y({a.Shape(0), n, n}, false, 0);
        RunPages(a, b, y.Data(), n, nullptr);
        return y;
    }

    void bmm_add_scale(Tensor<float> &y, const TensorView<float> &a, const TensorView<float> &b, const float scale)
    {
        assert(y.Dim() == 3 && y.Shape(1) == a.Shape(1) && y.Shape(2) == b.Shape(1));
        RunPages(a, b, y.Data(), 0, &scale);
    }

} // tlib::ops
