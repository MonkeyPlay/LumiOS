// LumiOS addition, replaces upstream's tlib_linear_shared.h: one generic way to split
// work between the calling task and the helper task on the other core.
#ifndef TLIB_PARALLEL_H_
#define TLIB_PARALLEL_H_

#include <cstdint>

namespace tlib::ops
{

    inline constexpr unsigned kMaxWorkers{2};

    /**
     * Processes the rows [begin, end). worker is 0 or 1 and unique among the tasks that
     * run at the same time, so it can select a scratch buffer.
     */
    using RangeFn = void (*)(const void *context, uint32_t begin, uint32_t end, unsigned worker);

    /**
     * Calls fn until all rows [0, n) are done, at most grain rows per call. Rows are
     * handed out on demand, so a core that is busy with something else simply does less.
     * Returns when all rows are finished.
     */
    void ParallelFor(uint32_t n, uint32_t grain, RangeFn fn, const void *context);

} // tlib::ops

#endif
