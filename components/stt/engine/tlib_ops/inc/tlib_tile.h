// LumiOS addition: matrix multiplication with a bounded amount of internal SRAM.
//
// The kernels are only fast when the right operand is in internal SRAM. Upstream copies
// the whole operand there, which needs up to 259 KB. Here it is copied in tiles of as
// many rows as currently fit, and each tile is multiplied with all rows of the left
// operand. The arithmetic per output element does not change, so neither do results.
#ifndef TLIB_TILE_H_
#define TLIB_TILE_H_

#include <cstdint>

#include <tlib_heap.h>
#include <tlib_parallel.h>

namespace tlib::ops
{

    /** Multiplies n rows of a with m rows of b, inner dimension k. c is the bias or null. */
    template <typename In, typename Out>
    using KernelFn = void (*)(const In *a, const In *b, const int32_t *c, Out *y, uint32_t k, uint32_t n, uint32_t m, uint8_t shift);

    /** Writes the rows [begin, end) of the right operand to dst. */
    template <typename In>
    using TileLoadFn = void (*)(const void *context, In *dst, uint32_t begin, uint32_t end);

    template <typename In, typename Out>
    struct TiledProduct
    {
        KernelFn<In, Out> kernel;
        const In *a;                         /*!< [n, k] left operand, any memory */
        const In *b{nullptr};                /*!< [m, k] right operand, any memory; or use load */
        TileLoadFn<In> load{nullptr};        /*!< Produces the right operand if b is null */
        const void *load_context{nullptr};
        const int32_t *c{nullptr};           /*!< [m] bias */
        Out *y;                              /*!< [n, m] output */
        uint32_t k, n, m;
        uint8_t shift{0};
        /**
         * Relative position window: output row i covers only the m_out columns of the
         * product that start at n - 1 - i. Off if 0.
         */
        uint32_t m_out{0};
        /** If set: y = (y + product) * scale instead of y = product */
        const float *accumulate_scale{nullptr};
    };

    template <typename In, typename Out>
    void Run(const TiledProduct<In, Out> &product);

} // tlib::ops

#endif
