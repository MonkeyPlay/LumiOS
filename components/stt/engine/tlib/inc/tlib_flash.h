// Modified for LumiOS: the tensor source is now src/stt_model.cpp, which serves tensors
// from a memory-mapped partition or from a file streamed into PSRAM.
#ifndef TLIB_FLASH_H_
#define TLIB_FLASH_H_

#include <cstdint>

#include <tlib_heap.h>
#include <tlib_tensor.h>

namespace tlib::flash
{

    /**
     * Read-only view of a model tensor. With a file source the view of a layer tensor is
     * valid until the layer after the next one is requested.
     *
     * Never fails: if the model could not be read the view shows stale data of the right
     * shape and the store's error flag is set.
     */
    template <typename dtype>
    TensorView<dtype> MapTensor(const uint32_t tensor_id);

    /**
     * Copies a tensor into the specified heap.
     */
    template <typename dtype>
    Tensor<dtype> LoadTensor(const uint32_t tensor_id, const heap::Type type = heap::Type::PSRAM)
    {
        return Tensor<dtype>(MapTensor<dtype>(tensor_id), type);
    }

} // tlib::flash

#endif
