// Modified for LumiOS, see NOTICE.md.
#ifndef CONFORMER_TOKENIZER_H_
#define CONFORMER_TOKENIZER_H_

#include <tlib_tensor.h>

namespace conformer {

/**
 * Decodes a sequence of tokens into a text buffer.
 * 
 * @param   tokens  [n] uint32_t tensor, argmax of the output logits
 * @param   buffer  Receives the text without the leading space, always terminated. Whole
 *                  tokens that do not fit are left out.
 *
 * @returns the length of the complete text; the buffer holds less if it was too small
 */
size_t Decode(const tlib::TensorView<uint32_t> & tokens, char * buffer, size_t buffer_size);

} // conformer

#endif
