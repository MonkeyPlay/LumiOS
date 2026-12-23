// Modified for LumiOS: works in place and shares the rows between both cores.
#include "tlib_softmax.h"

#include <cassert>
#include <math.h>

#include <tlib_parallel.h>

namespace tlib::ops
{

    void softmax(Tensor<float> &x)
    {
        assert(x.Dim() == 3);

        struct Job
        {
            float *data;
            uint32_t n_cols;
        };
        const Job job{x.Data(), x.Shape(2)};
        const uint32_t n_rows{x.Shape(0) * x.Shape(1)};

        const auto rows = [](const void *context, uint32_t begin, uint32_t end, unsigned)
        {
            const auto &job{*static_cast<const Job *>(context)};
            const uint32_t n_cols{job.n_cols};
            float *data{job.data + begin * n_cols};

            for (uint32_t row = begin; row < end; row++)
            {
                float row_max{data[0]};

                for (uint32_t col = 0; col < n_cols; col++)
                {
                    if (data[col] > row_max)
                    {
                        row_max = data[col];
                    }
                }

                // sum(exp(x - max))
                float row_exp_sum{0.0f};
                for (uint32_t col = 0; col < n_cols; col++)
                {
                    const float exp = expf(data[col] - row_max);
                    data[col] = exp;
                    row_exp_sum += exp;
                }

                const float inv_row_exp_sum{1.0f / row_exp_sum};

                for (uint32_t col = 0; col < n_cols; col++)
                {
                    data[col] *= inv_row_exp_sum;
                }

                data += n_cols;
            }
        };
        ParallelFor(n_rows, 8, rows, &job);
    }

} // tlib::ops
