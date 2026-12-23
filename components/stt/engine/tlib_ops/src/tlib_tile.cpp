// LumiOS addition, see tlib_tile.h
#include "tlib_tile.h"

#include <algorithm>
#include <cassert>
#include <cstring>
#include <type_traits>

#include <tlib_tensor.h>

namespace tlib::ops
{

    namespace
    {

        template <typename In, typename Out>
        struct TileJob
        {
            const TiledProduct<In, Out> *p;
            const In *tile;
            uint32_t m0, m1;       /*!< Rows of the right operand in this tile */
            float *scratch;        /*!< One row per worker, only for accumulation */
            uint32_t scratch_cols;
        };

        template <typename In, typename Out>
        void RunRows(const void *context, const uint32_t begin, const uint32_t end, const unsigned worker)
        {
            const auto &job{*static_cast<const TileJob<In, Out> *>(context)};
            const auto &p{*job.p};
            const int32_t *const c{p.c != nullptr ? p.c + job.m0 : nullptr};

            // The tile is the whole operand: all rows with a single kernel call
            if (p.m_out == 0 && p.accumulate_scale == nullptr && job.m1 - job.m0 == p.m)
            {
                p.kernel(p.a + begin * p.k, job.tile, c, p.y + begin * p.m, p.k, end - begin, p.m, p.shift);
                return;
            }

            const uint32_t y_cols{p.m_out != 0 ? p.m_out : p.m};
            for (uint32_t row = begin; row < end; row++)
            {
                const uint32_t first{p.m_out != 0 ? p.n - 1 - row : 0};
                const uint32_t lo{std::max(job.m0, first)}, hi{std::min(job.m1, first + y_cols)};
                if (lo >= hi)
                {
                    continue;
                }
                const In *const a{p.a + row * p.k};
                const In *const b{job.tile + (lo - job.m0) * p.k};
                Out *const y{p.y + row * y_cols + (lo - first)};
                if constexpr (std::is_same_v<Out, float>)
                {
                    if (p.accumulate_scale != nullptr)
                    {
                        float *const tmp{job.scratch + worker * job.scratch_cols};
                        const float scale{*p.accumulate_scale};
                        p.kernel(a, b, nullptr, tmp, p.k, 1, hi - lo, p.shift);
                        for (uint32_t i = 0; i < hi - lo; i++)
                        {
                            y[i] = (tmp[i] + y[i]) * scale;
                        }
                        continue;
                    }
                }
                p.kernel(a, b, c != nullptr ? c + (lo - job.m0) : nullptr, y, p.k, 1, hi - lo, p.shift);
            }
        }

    } // namespace

    template <typename In, typename Out>
    void Run(const TiledProduct<In, Out> &p)
    {
        const size_t row_bytes{p.k * sizeof(In)};
        assert(row_bytes % 16 == 0);
        assert(p.accumulate_scale == nullptr || p.c == nullptr);

        const size_t scratch_per_row{p.accumulate_scale != nullptr ? kMaxWorkers * sizeof(float) : 0};
        const size_t slack{p.accumulate_scale != nullptr ? 64U : 0U};
        const size_t available{heap::LargestFree(heap::Type::SRAM)};
        // If SRAM is exhausted this still works from PSRAM, one small tile at a time
        uint32_t tile_rows{available > slack ? static_cast<uint32_t>((available - slack) / (row_bytes + scratch_per_row)) : 0};
        tile_rows = std::clamp<uint32_t>(tile_rows, 1, p.m);

        Tensor<In> tile({tile_rows, p.k}, false, 0, heap::Type::SRAM);
        Tensor<float> scratch;
        // Rounded so that both rows are 16 byte aligned
        const uint32_t scratch_cols{(tile_rows + 3) / 4 * 4};
        if (p.accumulate_scale != nullptr)
        {
            scratch = Tensor<float>({kMaxWorkers, scratch_cols}, false, 0, heap::Type::SRAM);
        }

        for (uint32_t m0 = 0; m0 < p.m; m0 += tile_rows)
        {
            const uint32_t m1{std::min(m0 + tile_rows, p.m)};
            if (p.b != nullptr)
            {
                std::memcpy(tile.Data(), p.b + m0 * p.k, (m1 - m0) * row_bytes);
            }
            else
            {
                p.load(p.load_context, tile.Data(), m0, m1);
            }
            const TileJob<In, Out> job{&p, tile.DataImm(), m0, m1, scratch.Data(), scratch_cols};
            ParallelFor(p.n, std::max<uint32_t>(1, p.n / 16), RunRows<In, Out>, &job);
        }
    }

    template void Run(const TiledProduct<int8_t, int8_t> &);
    template void Run(const TiledProduct<int8_t, float> &);
    template void Run(const TiledProduct<float, float> &);

} // tlib::ops
