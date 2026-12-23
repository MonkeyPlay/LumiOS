// Modified for LumiOS, see NOTICE.md.
#ifndef TLIB_SOFTMAX_H_
#define TLIB_SOFTMAX_H_

#include <tlib_tensor.h>

namespace tlib::ops
{

    /**
     * Computes the softmax along the last dimension, in place.
     *
     * @param   x   [p, n, m] float tensor, input and output
     */
    void softmax(Tensor<float> &x);

} // tlib::ops

#endif
