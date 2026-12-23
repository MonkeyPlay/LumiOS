// Modified for LumiOS: transposes while calculating instead of in a copy.
#include "tlib_glu.h"

#include <cassert>
#include <cmath>

#include <tlib_tensor.h>

namespace tlib::ops
{

    Tensor<float> glu(const Tensor<float> &x)
    {
        assert(x.Dim() == 2);
        assert(x.Shape(1) % 2 == 0);

        Tensor<float> out({x.Shape(1) / 2, x.Shape(0)}, false, 0);

        const uint32_t n_rows{x.Shape(0)}, half{x.Shape(1) / 2};
        const float *x_data{x.DataImm()};
        float *out_data{out.Data()};

        for (uint32_t col = 0; col < half; col++)
        {
            const float *value{x_data + col};
            for (uint32_t row = 0; row < n_rows; row++)
            {
                *out_data++ = value[0] * (1.0f / (1.0f + expf(-value[half])));
                value += 2 * half;
            }
        }

        return out;
    }

} // tlib::ops
