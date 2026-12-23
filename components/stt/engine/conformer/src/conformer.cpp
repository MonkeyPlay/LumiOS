// Modified for LumiOS: hook before each layer, for prefetching and cancelling.
#include "conformer.h"


#include <conformer_tensor_ids.h>
#include <conformer_pos_encode.h>
#include <conformer_layer.h>

#include <tlib_ops.h>
#include <tlib_flash.h>

namespace conformer
{

    // Input shift for linear layer of the decoder
    static constexpr const uint8_t kDecoderInputShift{5};

    tlib::Tensor<float> Forward(const tlib::TensorView<float> &pre_enc, const LayerHook hook, void *const hook_context)
    {
        auto [x, pos_enc] = PosEncode(pre_enc);

        for (uint16_t i = 0; i < kLayers; i++)
        {
            if (!hook(hook_context, i))
            {
                return tlib::Tensor<float>();
            }
            x = Layer(x, pos_enc, i);
        }

        if (!hook(hook_context, kLayers))
        {
            return tlib::Tensor<float>();
        }
        auto x_q = tlib::ops::quantize(x, kDecoderInputShift);

        x = tlib::ops::linear_deq(
            x_q,
            tlib::flash::MapTensor<int8_t>(DECODER_LINEAR_WEIGHT_Q_INT8),
            tlib::flash::LoadTensor<int32_t>(DECODER_LINEAR_BIAS_Q_INT32, tlib::heap::Type::SRAM));

        return x;
    }

} // conformer
