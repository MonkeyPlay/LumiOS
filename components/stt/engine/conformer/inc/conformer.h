// Modified for LumiOS, see NOTICE.md.
#ifndef CONFORMER_H_
#define CONFORMER_H_

#include <tlib_tensor.h>

namespace conformer {

// Embedding dimension of the conformer model
inline constexpr const uint32_t kEmbeddingDimension{176};
// Number of conformer layers
inline constexpr const uint16_t kLayers{16};

/**
 * Called before layer 0..kLayers-1 and with kLayers before the decoder. Returning false
 * ends the forward pass.
 */
using LayerHook = bool (*)(void * context, uint32_t layer);

/**
 * Forward pass through the conformer.
 * 
 * @param   x   [n, m] float tensor, input embeddings (output of PreEncode). n must be a
 *              multiple of 4 and at least 4.
 * 
 * @returns [n, n_vocab] float tensor, logits. Empty (Dim() == 0) if the hook returned false.
 */
tlib::Tensor<float> Forward(const tlib::TensorView<float> & pre_enc, LayerHook hook, void * hook_context);

} // conformer

#endif
