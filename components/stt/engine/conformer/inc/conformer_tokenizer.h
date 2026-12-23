// Modified for LumiOS, see NOTICE.md.
#ifndef CONFORMER_TOKENIZER_H_
#define CONFORMER_TOKENIZER_H_

#include <tlib_tensor.h>

namespace conformer {

// The output that stands for "no token" in CTC. Tokens are 0 to kBlankToken - 1.
inline constexpr uint32_t kBlankToken{1024};

// Text of a token. A leading space starts a new word.
const char * Piece(uint32_t token);

/**
 * Appends a token to a text in a buffer of limited size, for a loop over all tokens.
 *
 * @param   length      Length of the text in the buffer, 0 at first
 * @param   required    Length of the complete text, 0 at first
 * @param   full        Set once a token did not fit; nothing is added from then on
 */
void Write(uint32_t token, char * buffer, size_t buffer_size, size_t & length, size_t & required, bool & full);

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
