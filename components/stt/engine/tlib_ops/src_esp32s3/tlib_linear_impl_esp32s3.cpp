// Modified for LumiOS: these are plain kernels now, rows are shared between the cores one
// level up (tlib_tile.cpp). Upstream returned from the two dequantizing operators without
// waiting for the other core, so their output could be used before it was complete.
#include "tlib_linear_impl.h"

#include <cassert>

extern "C"
{

    void tlib_linear_b_relu_impl_lshift_esp32s3(const int8_t *a, const int8_t *b, const int32_t *c, int8_t *y, const uint32_t k16, const uint32_t n, const uint32_t m, const uint8_t lshift);
    void tlib_linear_b_relu_impl_rshift_esp32s3(const int8_t *a, const int8_t *b, const int32_t *c, int8_t *y, const uint32_t k16, const uint32_t n, const uint32_t m, const uint8_t rshift);

    void tlib_linear_relu_impl_lshift_esp32s3(const int8_t *a, const int8_t *b, int8_t *y, const uint32_t k16, const uint32_t n, const uint32_t m, const uint8_t lshift);
    void tlib_linear_relu_impl_rshift_esp32s3(const int8_t *a, const int8_t *b, int8_t *y, const uint32_t k16, const uint32_t n, const uint32_t m, const uint8_t rshift);

    void tlib_linear_deq_impl_shift00_esp32s3(const int8_t *a, const int8_t *b, float *y, const uint32_t k16, const uint32_t n, const uint32_t m);
    void tlib_linear_deq_impl_shift01_esp32s3(const int8_t *a, const int8_t *b, float *y, const uint32_t k16, const uint32_t n, const uint32_t m);
    void tlib_linear_deq_impl_shift02_esp32s3(const int8_t *a, const int8_t *b, float *y, const uint32_t k16, const uint32_t n, const uint32_t m);
    void tlib_linear_deq_impl_shift03_esp32s3(const int8_t *a, const int8_t *b, float *y, const uint32_t k16, const uint32_t n, const uint32_t m);
    void tlib_linear_deq_impl_shift04_esp32s3(const int8_t *a, const int8_t *b, float *y, const uint32_t k16, const uint32_t n, const uint32_t m);
    void tlib_linear_deq_impl_shift05_esp32s3(const int8_t *a, const int8_t *b, float *y, const uint32_t k16, const uint32_t n, const uint32_t m);
    void tlib_linear_deq_impl_shift06_esp32s3(const int8_t *a, const int8_t *b, float *y, const uint32_t k16, const uint32_t n, const uint32_t m);
    void tlib_linear_deq_impl_shift07_esp32s3(const int8_t *a, const int8_t *b, float *y, const uint32_t k16, const uint32_t n, const uint32_t m);
    void tlib_linear_deq_impl_shift08_esp32s3(const int8_t *a, const int8_t *b, float *y, const uint32_t k16, const uint32_t n, const uint32_t m);
    void tlib_linear_deq_impl_shift09_esp32s3(const int8_t *a, const int8_t *b, float *y, const uint32_t k16, const uint32_t n, const uint32_t m);
    void tlib_linear_deq_impl_shift10_esp32s3(const int8_t *a, const int8_t *b, float *y, const uint32_t k16, const uint32_t n, const uint32_t m);
    void tlib_linear_deq_impl_shift11_esp32s3(const int8_t *a, const int8_t *b, float *y, const uint32_t k16, const uint32_t n, const uint32_t m);
    void tlib_linear_deq_impl_shift12_esp32s3(const int8_t *a, const int8_t *b, float *y, const uint32_t k16, const uint32_t n, const uint32_t m);
    void tlib_linear_deq_impl_shift13_esp32s3(const int8_t *a, const int8_t *b, float *y, const uint32_t k16, const uint32_t n, const uint32_t m);
    void tlib_linear_deq_impl_shift14_esp32s3(const int8_t *a, const int8_t *b, float *y, const uint32_t k16, const uint32_t n, const uint32_t m);

    void tlib_linear_b_deq_impl_shift00_esp32s3(const int8_t *a, const int8_t *b, const int32_t *c, float *y, const uint32_t k16, const uint32_t n, const uint32_t m);
    void tlib_linear_b_deq_impl_shift01_esp32s3(const int8_t *a, const int8_t *b, const int32_t *c, float *y, const uint32_t k16, const uint32_t n, const uint32_t m);
    void tlib_linear_b_deq_impl_shift02_esp32s3(const int8_t *a, const int8_t *b, const int32_t *c, float *y, const uint32_t k16, const uint32_t n, const uint32_t m);
    void tlib_linear_b_deq_impl_shift03_esp32s3(const int8_t *a, const int8_t *b, const int32_t *c, float *y, const uint32_t k16, const uint32_t n, const uint32_t m);
    void tlib_linear_b_deq_impl_shift04_esp32s3(const int8_t *a, const int8_t *b, const int32_t *c, float *y, const uint32_t k16, const uint32_t n, const uint32_t m);
    void tlib_linear_b_deq_impl_shift05_esp32s3(const int8_t *a, const int8_t *b, const int32_t *c, float *y, const uint32_t k16, const uint32_t n, const uint32_t m);
    void tlib_linear_b_deq_impl_shift06_esp32s3(const int8_t *a, const int8_t *b, const int32_t *c, float *y, const uint32_t k16, const uint32_t n, const uint32_t m);
    void tlib_linear_b_deq_impl_shift07_esp32s3(const int8_t *a, const int8_t *b, const int32_t *c, float *y, const uint32_t k16, const uint32_t n, const uint32_t m);
    void tlib_linear_b_deq_impl_shift08_esp32s3(const int8_t *a, const int8_t *b, const int32_t *c, float *y, const uint32_t k16, const uint32_t n, const uint32_t m);
    void tlib_linear_b_deq_impl_shift09_esp32s3(const int8_t *a, const int8_t *b, const int32_t *c, float *y, const uint32_t k16, const uint32_t n, const uint32_t m);
    void tlib_linear_b_deq_impl_shift10_esp32s3(const int8_t *a, const int8_t *b, const int32_t *c, float *y, const uint32_t k16, const uint32_t n, const uint32_t m);
    void tlib_linear_b_deq_impl_shift11_esp32s3(const int8_t *a, const int8_t *b, const int32_t *c, float *y, const uint32_t k16, const uint32_t n, const uint32_t m);
    void tlib_linear_b_deq_impl_shift12_esp32s3(const int8_t *a, const int8_t *b, const int32_t *c, float *y, const uint32_t k16, const uint32_t n, const uint32_t m);
    void tlib_linear_b_deq_impl_shift13_esp32s3(const int8_t *a, const int8_t *b, const int32_t *c, float *y, const uint32_t k16, const uint32_t n, const uint32_t m);
    void tlib_linear_b_deq_impl_shift14_esp32s3(const int8_t *a, const int8_t *b, const int32_t *c, float *y, const uint32_t k16, const uint32_t n, const uint32_t m);

    void tlib_linear_impl_esp32s3(const float *a, const float *b, float *y, const uint32_t k4, const uint32_t n, const uint32_t m);
}

namespace tlib::ops::impl
{

    void linear_b_relu_impl_lshift(const int8_t *a, const int8_t *b, const int32_t *c, int8_t *y, const uint32_t k, const uint32_t n, const uint32_t m, const uint8_t lshift)
    {
        assert(k % 16 == 0);
        const uint32_t k16 = k / 16;
        tlib_linear_b_relu_impl_lshift_esp32s3(a, b, c, y, k16, n, m, lshift);
    }

    void linear_b_relu_impl_rshift(const int8_t *a, const int8_t *b, const int32_t *c, int8_t *y, const uint32_t k, const uint32_t n, const uint32_t m, const uint8_t rshift)
    {
        assert(k % 16 == 0);
        const uint32_t k16 = k / 16;
        tlib_linear_b_relu_impl_rshift_esp32s3(a, b, c, y, k16, n, m, rshift);
    }

    void linear_relu_impl_lshift(const int8_t *a, const int8_t *b, int8_t *y, const uint32_t k, const uint32_t n, const uint32_t m, const uint8_t lshift)
    {
        assert(k % 16 == 0);
        const uint32_t k16 = k / 16;
        tlib_linear_relu_impl_lshift_esp32s3(a, b, y, k16, n, m, lshift);
    }

    void linear_relu_impl_rshift(const int8_t *a, const int8_t *b, int8_t *y, const uint32_t k, const uint32_t n, const uint32_t m, const uint8_t rshift)
    {
        assert(k % 16 == 0);
        const uint32_t k16 = k / 16;
        tlib_linear_relu_impl_rshift_esp32s3(a, b, y, k16, n, m, rshift);
    }

    void linear_deq_impl(const int8_t *a, const int8_t *b, float *y, const uint32_t k, const uint32_t n, const uint32_t m, const uint8_t shift)
    {
        assert(shift < 15);
        assert(k % 16 == 0);
        const uint32_t k16 = k / 16;

        switch (shift)
        {
        case 0:
            tlib_linear_deq_impl_shift00_esp32s3(a, b, y, k16, n, m);
            return;
        case 1:
            tlib_linear_deq_impl_shift01_esp32s3(a, b, y, k16, n, m);
            return;
        case 2:
            tlib_linear_deq_impl_shift02_esp32s3(a, b, y, k16, n, m);
            return;
        case 3:
            tlib_linear_deq_impl_shift03_esp32s3(a, b, y, k16, n, m);
            return;
        case 4:
            tlib_linear_deq_impl_shift04_esp32s3(a, b, y, k16, n, m);
            return;
        case 5:
            tlib_linear_deq_impl_shift05_esp32s3(a, b, y, k16, n, m);
            return;
        case 6:
            tlib_linear_deq_impl_shift06_esp32s3(a, b, y, k16, n, m);
            return;
        case 7:
            tlib_linear_deq_impl_shift07_esp32s3(a, b, y, k16, n, m);
            return;
        case 8:
            tlib_linear_deq_impl_shift08_esp32s3(a, b, y, k16, n, m);
            return;
        case 9:
            tlib_linear_deq_impl_shift09_esp32s3(a, b, y, k16, n, m);
            return;
        case 10:
            tlib_linear_deq_impl_shift10_esp32s3(a, b, y, k16, n, m);
            return;
        case 11:
            tlib_linear_deq_impl_shift11_esp32s3(a, b, y, k16, n, m);
            return;
        case 12:
            tlib_linear_deq_impl_shift12_esp32s3(a, b, y, k16, n, m);
            return;
        case 13:
            tlib_linear_deq_impl_shift13_esp32s3(a, b, y, k16, n, m);
            return;
        case 14:
            tlib_linear_deq_impl_shift14_esp32s3(a, b, y, k16, n, m);
            return;
        default:
            assert(0);
            break;
        }
    }

    void linear_b_deq_impl(const int8_t *a, const int8_t *b, const int32_t *c, float *y, const uint32_t k, const uint32_t n, const uint32_t m, const uint8_t shift)
    {
        assert(shift < 15);
        assert(k % 16 == 0);
        const uint32_t k16 = k / 16;
        switch (shift)
        {
        case 0:
            tlib_linear_b_deq_impl_shift00_esp32s3(a, b, c, y, k16, n, m);
            return;
        case 1:
            tlib_linear_b_deq_impl_shift01_esp32s3(a, b, c, y, k16, n, m);
            return;
        case 2:
            tlib_linear_b_deq_impl_shift02_esp32s3(a, b, c, y, k16, n, m);
            return;
        case 3:
            tlib_linear_b_deq_impl_shift03_esp32s3(a, b, c, y, k16, n, m);
            return;
        case 4:
            tlib_linear_b_deq_impl_shift04_esp32s3(a, b, c, y, k16, n, m);
            return;
        case 5:
            tlib_linear_b_deq_impl_shift05_esp32s3(a, b, c, y, k16, n, m);
            return;
        case 6:
            tlib_linear_b_deq_impl_shift06_esp32s3(a, b, c, y, k16, n, m);
            return;
        case 7:
            tlib_linear_b_deq_impl_shift07_esp32s3(a, b, c, y, k16, n, m);
            return;
        case 8:
            tlib_linear_b_deq_impl_shift08_esp32s3(a, b, c, y, k16, n, m);
            return;
        case 9:
            tlib_linear_b_deq_impl_shift09_esp32s3(a, b, c, y, k16, n, m);
            return;
        case 10:
            tlib_linear_b_deq_impl_shift10_esp32s3(a, b, c, y, k16, n, m);
            return;
        case 11:
            tlib_linear_b_deq_impl_shift11_esp32s3(a, b, c, y, k16, n, m);
            return;
        case 12:
            tlib_linear_b_deq_impl_shift12_esp32s3(a, b, c, y, k16, n, m);
            return;
        case 13:
            tlib_linear_b_deq_impl_shift13_esp32s3(a, b, c, y, k16, n, m);
            return;
        case 14:
            tlib_linear_b_deq_impl_shift14_esp32s3(a, b, c, y, k16, n, m);
            return;
        default:
            assert(0);
            break;
        }
    }

    void linear_impl(const float *a, const float *b, float *y, const uint32_t k, const uint32_t n, const uint32_t m)
    {
        assert(k % 4 == 0);
        const uint32_t k4 = k / 4;
        tlib_linear_impl_esp32s3(a, b, y, k4, n, m);
    }

} // tlib::ops::impl
