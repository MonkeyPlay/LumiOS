// Modified for LumiOS: the relative positional shift only computes the elements that are
// used, the scores are combined in place, and operands are moved into SRAM in tiles.
#include "conformer_attention.h"

#include <array>

#include <conformer.h>
#include <conformer_tensor_ids.h>

#include <tlib_flash.h>
#include <tlib_ops.h>

namespace conformer
{

    static constexpr const TensorID linear_q_weight_base{ENCODER_LAYERS_0_SELF_ATTN_LINEAR_Q_WEIGHT_Q_INT8};
    static constexpr const TensorID linear_q_bias_base{ENCODER_LAYERS_0_SELF_ATTN_LINEAR_Q_BIAS_Q_INT32};
    static constexpr const TensorID linear_k_weight_base{ENCODER_LAYERS_0_SELF_ATTN_LINEAR_K_WEIGHT_Q_INT8};
    static constexpr const TensorID linear_k_bias_base{ENCODER_LAYERS_0_SELF_ATTN_LINEAR_K_BIAS_Q_INT32};
    static constexpr const TensorID linear_v_weight_base{ENCODER_LAYERS_0_SELF_ATTN_LINEAR_V_WEIGHT_Q_INT8};
    static constexpr const TensorID linear_v_bias_base{ENCODER_LAYERS_0_SELF_ATTN_LINEAR_V_BIAS_Q_INT32};
    static constexpr const TensorID linear_out_weight_base{ENCODER_LAYERS_0_SELF_ATTN_LINEAR_OUT_WEIGHT_Q_INT8};
    static constexpr const TensorID linear_out_bias_base{ENCODER_LAYERS_0_SELF_ATTN_LINEAR_OUT_BIAS_Q_INT32};
    static constexpr const TensorID linear_pos_weight_base{ENCODER_LAYERS_0_SELF_ATTN_LINEAR_POS_WEIGHT_Q_INT8};
    static constexpr const TensorID linear_pos_bias_u_base{ENCODER_LAYERS_0_SELF_ATTN_POS_BIAS_U_FLOAT32};
    static constexpr const TensorID linear_pos_bias_v_base{ENCODER_LAYERS_0_SELF_ATTN_POS_BIAS_V_FLOAT32};

    // Quantization shifts for inputs of linear layers in attention module
    static constexpr const std::array<uint8_t, kLayers> linear_q_input_shift{7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7};
    static constexpr const std::array<uint8_t, kLayers> linear_k_input_shift{7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7};
    static constexpr const std::array<uint8_t, kLayers> linear_v_input_shift{7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7};
    static constexpr const std::array<uint8_t, kLayers> linear_out_input_shift{2, 6, 6, 7, 7, 6, 7, 6, 6, 6, 6, 6, 6, 6, 6, 6};

    static constexpr const uint32_t kNumHeads{4};
    static constexpr const uint32_t kHeadDimension{kEmbeddingDimension / 4};
    static constexpr const float kScale{0.15075567228888181f}; /*!< 1.0 / sqrt(kHeadDimension) */
    static_assert(kEmbeddingDimension % kNumHeads == 0);

    tlib::Tensor<float> Attention(const tlib::TensorView<float> &x, const tlib::TensorView<int8_t> &pos_emb, const uint32_t layer_index)
    {
        auto x_q = tlib::ops::quantize(x, linear_q_input_shift.at(layer_index));

        // q_with_bias_u and q_with_bias_v
        tlib::Tensor<float> q_with_bias_u, q_with_bias_v;
        {
            auto query = tlib::ops::linear_deq(
                x_q,
                tlib::flash::MapTensor<int8_t>(GetLayerTensorID(linear_q_weight_base, layer_index)),
                tlib::flash::LoadTensor<int32_t>(GetLayerTensorID(linear_q_bias_base, layer_index), tlib::heap::Type::SRAM));
            query.View({query.Shape(0), kNumHeads, kHeadDimension});

            q_with_bias_u = tlib::Tensor<float>(query.Shape(), false, 0);
            q_with_bias_v = tlib::Tensor<float>(query.Shape(), false, 0);
            {
                auto bias_u = tlib::flash::LoadTensor<float>(GetLayerTensorID(linear_pos_bias_u_base, layer_index), tlib::heap::Type::SRAM);
                auto bias_v = tlib::flash::LoadTensor<float>(GetLayerTensorID(linear_pos_bias_v_base, layer_index), tlib::heap::Type::SRAM);
                assert(bias_u.Dim() == 2);
                assert(bias_v.Dim() == 2);
                assert(bias_u.Shape(0) == q_with_bias_u.Shape(1));
                assert(bias_u.Shape(1) == q_with_bias_u.Shape(2));
                assert(bias_v.Shape(0) == bias_u.Shape(0));
                assert(bias_v.Shape(1) == bias_u.Shape(1));
                const float *q_data{query.DataImm()}, *u_bias_data{bias_u.DataImm()}, *v_bias_data{bias_v.DataImm()};
                float *qu_data{q_with_bias_u.Data()}, *qv_data{q_with_bias_v.Data()};
                for (uint32_t i = 0; i < q_with_bias_u.Shape(0); i++)
                {
                    for (uint32_t j = 0; j < bias_u.Numel(); j++)
                    {
                        *qu_data = *q_data + u_bias_data[j];
                        *qv_data = *q_data + v_bias_data[j];
                        qu_data++;
                        qv_data++;
                        q_data++;
                    }
                }
            }

            q_with_bias_u = tlib::ops::transpose(q_with_bias_u, 0, 1);
            q_with_bias_v = tlib::ops::transpose(q_with_bias_v, 0, 1);
        }

        // scores = shift(q_with_bias_v * p^T)
        tlib::Tensor<float> scores;
        {
            auto p = tlib::ops::linear_deq(
                pos_emb,
                tlib::flash::MapTensor<int8_t>(GetLayerTensorID(linear_pos_weight_base, layer_index)));
            p.View({p.Shape(0), kNumHeads, kHeadDimension});
            p = tlib::ops::transpose(p, 0, 1);
            scores = tlib::ops::bmm_relative_shift(q_with_bias_v, p);
        }
        q_with_bias_v = tlib::Tensor<float>();

        // scores = (scores + q_with_bias_u * key^T) * kScale
        {
            auto key = tlib::ops::linear_deq(
                x_q,
                tlib::flash::MapTensor<int8_t>(GetLayerTensorID(linear_k_weight_base, layer_index)),
                tlib::flash::LoadTensor<int32_t>(GetLayerTensorID(linear_k_bias_base, layer_index), tlib::heap::Type::SRAM));
            key.View({key.Shape(0), kNumHeads, kHeadDimension});
            key = tlib::ops::transpose(key, 0, 1);
            tlib::ops::bmm_add_scale(scores, q_with_bias_u, key, kScale);
        }
        q_with_bias_u = tlib::Tensor<float>();

        tlib::ops::softmax(scores);

        auto value = tlib::ops::linear_deq(
            x_q,
            tlib::flash::MapTensor<int8_t>(GetLayerTensorID(linear_v_weight_base, layer_index)),
            tlib::flash::LoadTensor<int32_t>(GetLayerTensorID(linear_v_bias_base, layer_index), tlib::heap::Type::SRAM));
        value.View({value.Shape(0), kNumHeads, kHeadDimension});
        value = tlib::ops::transpose(value, 0, 1);
        value = tlib::ops::transpose(value, 1, 2);
        x_q = tlib::Tensor<int8_t>();

        scores = tlib::ops::bmm(scores, value);

        scores = tlib::ops::transpose(scores, 0, 1);
        scores.View({scores.Shape(0), scores.Shape(1) * scores.Shape(2)});

        auto scores_q = tlib::ops::quantize(scores, linear_out_input_shift.at(layer_index));

        return tlib::ops::linear_deq(
            scores_q,
            tlib::flash::MapTensor<int8_t>(GetLayerTensorID(linear_out_weight_base, layer_index)),
            tlib::flash::LoadTensor<int32_t>(GetLayerTensorID(linear_out_bias_base, layer_index), tlib::heap::Type::SRAM));
    }

} // conformer
