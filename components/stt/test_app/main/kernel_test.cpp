#include "kernel_test.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <esp_heap_caps.h>

#include <tlib_linear_impl.h>
#include <tlib_quantize_impl.h>

using namespace tlib::ops::impl;

static int32_t Dot(const int8_t *a, const int8_t *b, uint32_t k)
{
    int32_t sum{0};
    for (uint32_t i = 0; i < k; i++)
        sum += a[i] * b[i];
    return sum;
}

bool kernels_match_reference(void)
{
    // The largest inner dimension the model uses is 3520
    constexpr uint32_t kMaxK{3520}, kN{5}, kM{7};
    static const uint32_t inner[]{16, 32, 176, 704, 1584, 3520};
    auto *a = static_cast<int8_t *>(heap_caps_aligned_alloc(16, kN * kMaxK + 16, MALLOC_CAP_SPIRAM));
    auto *b = static_cast<int8_t *>(heap_caps_aligned_alloc(16, kM * kMaxK + 16, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    static int32_t bias[kM];
    static float y[kN * kM + 1];
    static int8_t y8[kN * kM + 1];
    if (a == nullptr || b == nullptr)
        return false;
    int bad{0};

    for (const uint32_t k : inner)
    {
        for (uint32_t i = 0; i < kN * k; i++)
            a[i] = static_cast<int8_t>(rand());
        for (uint32_t i = 0; i < kM * k; i++)
            b[i] = static_cast<int8_t>(rand());
        for (int32_t &v : bias)
            v = rand() % 200001 - 100000;

        for (int shift = 0; shift < 15; shift++)
        {
            for (const bool with_bias : {false, true})
            {
                y[kN * kM] = 1234.0f;
                with_bias ? linear_b_deq_impl(a, b, bias, y, k, kN, kM, shift) : linear_deq_impl(a, b, y, k, kN, kM, shift);
                for (uint32_t i = 0; i < kN * kM; i++)
                    bad += y[i] != std::ldexp(static_cast<float>(Dot(a + i / kM * k, b + i % kM * k, k) + (with_bias ? bias[i % kM] : 0)), -shift);
                bad += y[kN * kM] != 1234.0f;

                for (const bool left : {false, true})
                {
                    if (left && shift > 4)
                        continue;
                    y8[kN * kM] = 99;
                    if (with_bias)
                        left ? linear_b_relu_impl_lshift(a, b, bias, y8, k, kN, kM, shift) : linear_b_relu_impl_rshift(a, b, bias, y8, k, kN, kM, shift);
                    else
                        left ? linear_relu_impl_lshift(a, b, y8, k, kN, kM, shift) : linear_relu_impl_rshift(a, b, y8, k, kN, kM, shift);
                    for (uint32_t i = 0; i < kN * kM; i++)
                    {
                        int32_t v{Dot(a + i / kM * k, b + i % kM * k, k) + (with_bias ? bias[i % kM] : 0)};
                        v = left ? v * (1 << shift) : v >> shift;
                        bad += y8[i] != std::clamp<int32_t>(v, 0, 127);
                    }
                    bad += y8[kN * kM] != 99;
                }
            }
        }
    }

    auto *fa = reinterpret_cast<float *>(a), *fb = reinterpret_cast<float *>(b);
    for (const uint32_t k : {4U, 44U, 72U, 208U, 256U})
    {
        for (uint32_t i = 0; i < kN * k; i++)
            fa[i] = (rand() % 2001 - 1000) / 500.0f;
        for (uint32_t i = 0; i < kM * k; i++)
            fb[i] = (rand() % 2001 - 1000) / 500.0f;
        linear_impl(fa, fb, y, k, kN, kM);
        for (uint32_t i = 0; i < kN * kM; i++)
        {
            float sum{0}, magnitude{0};
            for (uint32_t j = 0; j < k; j++)
            {
                const float product{fa[i / kM * k + j] * fb[i % kM * k + j]};
                sum += product;
                magnitude += std::fabs(product);
            }
            bad += std::fabs(sum - y[i]) > magnitude * 1e-5f;
        }
    }

    for (int shift = 0; shift < 8; shift++)
    {
        for (uint32_t i = 0; i < 400; i++)
            fa[i] = (rand() % 200001 - 100000) / 60000.0f * (256 >> shift);
        int8_t *const q{b};
        quantize_impl(fa, q, 400, shift);
        for (uint32_t i = 0; i < 400; i++)
            bad += q[i] != std::clamp<long>(std::lrint(std::ldexp(fa[i], shift)), -128, 127);
    }
    heap_caps_free(a);
    heap_caps_free(b);
    if (bad != 0)
        printf("STTTEST %d kernel results differ\n", bad);
    return bad == 0;
}
