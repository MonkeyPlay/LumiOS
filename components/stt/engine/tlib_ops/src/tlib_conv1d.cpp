// Modified for LumiOS: channels are shared between both cores, each with its own buffers.
#include "tlib_conv1d.h"

#include <cassert>

#include <tlib_heap.h>
#include <tlib_linear_impl.h>
#include <tlib_parallel.h>

namespace tlib::ops
{

    /**
     * Extracts sliding windows for a single channel into a 2D tensor.
     *
     * ic           input channels
     * in_len       input length
     * out_len      output length
     *
     * @param y_data        [out_len, k] int8_t tensor, output
     * @param pad_data      [in_len+k-1] int8_t tensor, buffer for padding
     * @param x             [ic, in_len] int8_t tensor, input
     * @param ci            Channel index to unfold
     * @param k             Kernel size
     */
    static void unfold_channel(int8_t *y_data, int8_t *pad_data, const TensorView<int8_t> &x, const uint32_t ci, const uint8_t k)
    {
        const uint32_t in_len = x.Shape(1);
        const uint8_t p = (k - 1) / 2;
        assert(p != 0);

        const int8_t *x_data{x.DataImm()};
        const uint32_t ch_offset{ci * in_len};

        const size_t padded_len{in_len + k - 1};

        // pre-pad channel data with p zeros on the left and k-1-p zeros on the right
        std::memset(pad_data, 0, p);
        std::memcpy(pad_data + p, x_data + ch_offset, in_len);
        std::memset(pad_data + p + in_len, 0, padded_len - p - in_len);

        for (uint32_t i = 0; i < in_len; i++)
        {
            std::memcpy(y_data, pad_data, k);
            y_data += k;
            pad_data += 1;
        }
    }

    Tensor<float> conv1d_dw_deq(const TensorView<int8_t> &x, const TensorView<int8_t> &w, const TensorView<int32_t> &b)
    {
        assert(x.Dim() == 2);
        assert(w.Dim() == 3);
        assert(b.Dim() == 1);
        assert(w.Shape(1) == 1);
        assert(x.Shape(0) == w.Shape(0));
        assert(x.Shape(0) == b.Shape(0));

        // Output channels
        const uint32_t oc{w.Shape(0)};
        // Kernel size
        const uint32_t k{w.Shape(2)};
        // Input length (=output length)
        const uint32_t in_len{x.Shape(1)};

        Tensor<float> y{{oc, in_len}, false, 0};
        // Per worker: unfolded channel data, then intermediate padding data
        const uint32_t unfolded_bytes{in_len * k};
        const uint32_t worker_bytes{(unfolded_bytes + in_len + k - 1 + 15) / 16 * 16};
        Tensor<int8_t> buffers{{kMaxWorkers, worker_bytes}, false, 0, tlib::heap::Type::SRAM};

        struct Job
        {
            const TensorView<int8_t> &x, &w;
            const TensorView<int32_t> &b;
            float *y;
            int8_t *buffers;
            uint32_t unfolded_bytes, worker_bytes, k, in_len;
        };
        const Job job{x, w, b, y.Data(), buffers.Data(), unfolded_bytes, worker_bytes, k, in_len};

        // TODO: Can also fuse batchnorm into this by altering weight and bias during export.

        const auto channels = [](const void *context, uint32_t begin, uint32_t end, unsigned worker)
        {
            const auto &job{*static_cast<const Job *>(context)};
            int8_t *const unfolded{job.buffers + worker * job.worker_bytes};
            const uint8_t shift = job.x.Shift() + job.w.Shift();
            for (uint32_t i = begin; i < end; i++)
            {
                unfold_channel(unfolded, unfolded + job.unfolded_bytes, job.x, i, job.k);
                impl::linear_b_deq_impl(unfolded, job.w.DataImm() + i * job.k, job.b.DataImm() + i, job.y + i * job.in_len, job.k, job.in_len, 1, shift);
            }
        };
        ParallelFor(oc, 8, channels, &job);

        return y;
    }

} // tlib::ops
