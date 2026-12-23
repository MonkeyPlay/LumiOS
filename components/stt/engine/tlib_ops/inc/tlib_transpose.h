// Modified for LumiOS, see NOTICE.md.
#ifndef TLIB_TRANSPOSE_H_
#define TLIB_TRANSPOSE_H_

#include <cassert>

#include <tlib_tensor.h>

namespace tlib::ops
{

    /**
     * Transposes the given matrix x by swapping the two specified dimensions.
     * Important: Currently, only transposition between adjacent dimensions is supported.
     *
     * @param x         [...] dtype tensor, input
     * @param dim0      First dimension to swap
     * @param dim1      Second dimension to swap
     * @param location  Location for output buffer
     * @returns         [...] dtype tensor, output
     */

    template <typename dtype>
    inline Tensor<dtype> transpose(const TensorView<dtype> &x, const uint8_t dim0, const uint8_t dim1, const heap::Type location = heap::kDefaultLocation)
    {
        assert(dim0 <= x.Dim());
        assert(dim1 <= x.Dim());
        assert(dim0 != dim1);

        assert(dim1 == dim0 + 1);

        auto y_shape = x.Shape();
        std::swap(y_shape.at(dim0), y_shape.at(dim1));
        Tensor<dtype> y(y_shape, x.Quantized(), x.Shift(), location);

        // LumiOS: plain loops instead of a division per dimension and element
        const uint32_t rows{x.Shape(dim0)}, cols{x.Shape(dim1)}, inner{x.Stride(dim1)};
        const uint32_t block{rows * cols * inner};
        const uint32_t n_blocks{static_cast<uint32_t>(x.Numel() / block)};
        const dtype *x_data{x.DataImm()};
        dtype *y_data{y.Data()};

        for (uint32_t i = 0; i < n_blocks; i++)
        {
            for (uint32_t c = 0; c < cols; c++)
            {
                const dtype *src{x_data + c * inner};
                for (uint32_t r = 0; r < rows; r++)
                {
                    if (inner == 1)
                    {
                        *y_data = *src;
                    }
                    else
                    {
                        std::memcpy(y_data, src, inner * sizeof(dtype));
                    }
                    y_data += inner;
                    src += cols * inner;
                }
            }
            x_data += block;
        }

        return y;
    }

} // tlib::ops

#endif
