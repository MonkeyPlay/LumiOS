// Modified for LumiOS, see NOTICE.md.
#include "tlib_quantize_impl.h"

#include <cmath>
#include <cassert>
#include <cstdint>
#include <algorithm>

namespace tlib::ops::impl
{

    void quantize_impl(const float *a, int8_t *a_q, uint32_t n, uint8_t shift)
    {
        const float scale = std::powf(2.0f, shift);

        for (uint32_t i = 0; i < n; i++)
        {
            // Clamped first: converting an out-of-range float is undefined
            a_q[i] = static_cast<int8_t>(std::clamp(std::round(a[i] * scale), -128.0f, 127.0f));
        }
    }

} // tlib::ops::impl
