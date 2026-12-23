// Modified for LumiOS: bmm is tiled, and the two attention products that are followed by
// other element-wise steps upstream do those steps in place.
#ifndef TLIB_BMM_H_
#define TLIB_BMM_H_

#include <tlib_tensor.h>

namespace tlib::ops
{

    /**
     * Performs a batched matrix multiplication, y[i] = a[i]*b[i]^T
     *
     * @param   [p, n, k] float tensor, input a
     * @param   [p, m, k] float tensor, input b
     *
     * @return  [p, n, m] float tensor, output
     */
    Tensor<float> bmm(const TensorView<float> &a, const TensorView<float> &b);

    /**
     * The first n columns of the relative positional shift of bmm(a, b). Only the
     * elements that survive the shift and the crop are computed: y[i][j] is the product
     * of row i of a and row n - 1 - i + j of b.
     *
     * @param   [p, n, k] float tensor, input a
     * @param   [p, 2*n-1, k] float tensor, input b
     *
     * @return  [p, n, n] float tensor, output
     */
    Tensor<float> bmm_relative_shift(const TensorView<float> &a, const TensorView<float> &b);

    /**
     * Calculates y = (y + bmm(a, b)) * scale in place.
     */
    void bmm_add_scale(Tensor<float> &y, const TensorView<float> &a, const TensorView<float> &b, const float scale);

} // tlib::ops

#endif
