#include "stt_model.h"

#include <algorithm>
#include <cstring>

#include <fcntl.h>
#include <unistd.h>

#include <conformer.h>
#include <conformer_tensor_ids.h>
#include <stt_engine_config.h>
#include <tlib_flash.h>

namespace speech
{

    ModelStore g_model;

    namespace
    {

        // Type codes in the file
        constexpr uint8_t kInt8{1}, kInt32{5}, kFloat32{7};

        struct TensorSpec
        {
            uint32_t offset; // of the tensor header, from the end of the meta data
            uint8_t type;
            uint8_t dims;
            uint32_t shape[4];
        };

        // Layout of the one model this engine works with (SHA-256 in tools/fetch_model.sh):
        // the first 4 tensors, those of layer 0, and the last 6. The other layers repeat
        // layer 0. Shapes and addresses come from here and not from the file, so that a
        // damaged file cannot make the engine access memory out of bounds.
        constexpr TensorSpec kSpecs[]{
            {0, kInt8, 4, {176, 1, 4, 4}}, // 0
            {2880, kInt32, 1, {176}},
            {3648, kInt8, 4, {176, 176, 3, 3}},
            {282496, kInt8, 2, {176, 3520}},
            {902080, kFloat32, 1, {176}}, // 4
            {902848, kFloat32, 1, {176}},
            {903616, kInt8, 2, {704, 176}},
            {1027584, kInt32, 1, {704}},
            {1030464, kInt8, 2, {176, 704}},
            {1154432, kInt32, 1, {176}},
            {1155200, kFloat32, 1, {176}},
            {1155968, kFloat32, 1, {176}},
            {1156736, kInt8, 2, {352, 176}},
            {1218752, kInt32, 1, {352}},
            {1220224, kInt8, 3, {176, 1, 32}},
            {1225920, kInt32, 1, {176}},
            {1226688, kFloat32, 1, {176}},
            {1227456, kFloat32, 1, {176}},
            {1228224, kFloat32, 1, {176}},
            {1228992, kFloat32, 1, {176}},
            {1229760, kInt8, 2, {176, 176}},
            {1260800, kInt32, 1, {176}},
            {1261568, kFloat32, 1, {176}},
            {1262336, kFloat32, 1, {176}},
            {1263104, kFloat32, 2, {4, 44}},
            {1263872, kFloat32, 2, {4, 44}},
            {1264640, kInt8, 2, {176, 176}},
            {1295680, kInt32, 1, {176}},
            {1296448, kInt8, 2, {176, 176}},
            {1327488, kInt32, 1, {176}},
            {1328256, kInt8, 2, {176, 176}},
            {1359296, kInt32, 1, {176}},
            {1360064, kInt8, 2, {176, 176}},
            {1391104, kInt32, 1, {176}},
            {1391872, kInt8, 2, {176, 176}},
            {1422912, kFloat32, 1, {176}},
            {1423680, kFloat32, 1, {176}},
            {1424448, kInt8, 2, {704, 176}},
            {1548416, kInt32, 1, {704}},
            {1551296, kInt8, 2, {176, 704}},
            {1675264, kInt32, 1, {176}},
            {1676032, kFloat32, 1, {176}},
            {1676800, kFloat32, 1, {176}},
            {13309888, kInt8, 2, {1025, 176}}, // 628
            {13490352, kInt32, 1, {1025}},
            {13494512, kInt8, 2, {999, 176}},
            {13670400, kFloat32, 1, {80}},
            {13670784, kFloat32, 1, {80}},
            {13671168, kFloat32, 2, {80, 256}},
        };
        constexpr uint32_t kTensorCount{634};
        constexpr uint32_t kContentBytes{13818688}; // as stated in the file, the rest is padding
        constexpr uint32_t kFirstLayerTensor{4};
        constexpr uint32_t kTailTensor{628};
        constexpr uint32_t kTailSpec{kFirstLayerTensor + conformer::kTensorsPerLayer};
        constexpr uint32_t kLayerStart{902080}, kLayerBytes{775488};
        constexpr uint32_t kDecoderStart{13309888}, kResidentStart{13494512};
        constexpr uint32_t kDataBytes{kContentBytes - kFlashMetaPartitionSize};
        static_assert(kLayerStart + conformer::kLayers * kLayerBytes == kDecoderStart);

        constexpr char kMagic[]{"CONFORMER1"}; // stored including the terminating zero
        constexpr uint32_t kHeaderBytes{sizeof(kMagic) + 4 + 8 + kTensorCount * 4};

        // The kernels read up to 16 bytes past the end of their left operand
        constexpr size_t kSlack{64};
        constexpr size_t kIoBytes{8 * 1024};
        constexpr size_t kSector{512};
        constexpr size_t kReaderStack{4096}; // FATFS and the SD driver run on it

        uint32_t GroupStart(const int group)
        {
            if (group == kGroupPreEncode)
                return 0;
            if (group < kGroupDecoder)
                return kLayerStart + (group - kGroupLayer0) * kLayerBytes;
            return group == kGroupDecoder ? kDecoderStart : kResidentStart;
        }

        uint32_t GroupBytes(const int group)
        {
            return (group + 1 < kGroupCount ? GroupStart(group + 1) : kDataBytes) - GroupStart(group);
        }

        constexpr size_t kSlotBytes[2]{kLayerStart + kSlack, kLayerBytes + kSlack};
        constexpr size_t kResidentBytes{kDataBytes - kResidentStart + kSlack};

        const TensorSpec &Spec(const uint32_t id, uint32_t *layer)
        {
            *layer = 0;
            if (id >= kTailTensor)
                return kSpecs[kTailSpec + id - kTailTensor];
            if (id < kFirstLayerTensor)
                return kSpecs[id];
            *layer = (id - kFirstLayerTensor) / conformer::kTensorsPerLayer;
            return kSpecs[kFirstLayerTensor + (id - kFirstLayerTensor) % conformer::kTensorsPerLayer];
        }

    } // namespace

    size_t ModelStore::FilePsram(void) { return kSlotBytes[0] + kSlotBytes[1] + kResidentBytes; }
    size_t ModelStore::FileSram(void) { return kIoBytes + kReaderStack; }

    bool ModelStore::HeaderIsValid(const uint8_t *meta) const
    {
        uint32_t count;
        uint64_t size;
        std::memcpy(&count, meta + sizeof(kMagic), sizeof(count));
        std::memcpy(&size, meta + sizeof(kMagic) + 4, sizeof(size));
        if (std::memcmp(meta, kMagic, sizeof(kMagic)) != 0 || count != kTensorCount || size != kContentBytes)
        {
            return false;
        }
        for (uint32_t id = 0; id < kTensorCount; id++)
        {
            uint32_t offset, layer;
            std::memcpy(&offset, meta + sizeof(kMagic) + 12 + id * 4, sizeof(offset));
            const TensorSpec &spec{Spec(id, &layer)};
            if (offset != spec.offset + layer * kLayerBytes)
            {
                return false;
            }
        }
        return true;
    }

    stt_err_t ModelStore::Open(const stt_config_t &config)
    {
        error_ = STT_OK;
        wait_us = 0;
        if (config.source == STT_MODEL_FILE)
        {
            return OpenFile(config);
        }
        const uint8_t *data{nullptr};
        switch (port::MapPartition(config.location, kContentBytes, &mapping_, &data))
        {
        case port::MapResult::Ok:
            break;
        case port::MapResult::TooSmall:
            return STT_ERR_BAD_MODEL;
        default:
            return STT_ERR_NO_MODEL;
        }
        if (!HeaderIsValid(data))
        {
            return STT_ERR_BAD_MODEL;
        }
        mapped_ = data + kFlashMetaPartitionSize;
        for (uint32_t id = 0; id < kTensorCount; id++)
        {
            uint32_t layer, dims;
            const uint32_t *shape;
            uint8_t shift;
            Tensor(id, Spec(id, &layer).type, &shift, &shape, &dims);
        }
        return error_;
    }

    stt_err_t ModelStore::OpenFile(const stt_config_t &config)
    {
        file_ = open(config.location, O_RDONLY);
        if (file_ < 0)
        {
            return STT_ERR_NO_MODEL;
        }
        io_buffer_ = static_cast<uint8_t *>(port::Alloc(port::Memory::Dma, kIoBytes));
        if (io_buffer_ == nullptr)
        {
            return STT_ERR_NO_SRAM;
        }
        static_assert(kHeaderBytes <= kIoBytes);
        if (lseek(file_, 0, SEEK_END) < static_cast<off_t>(kContentBytes))
        {
            return STT_ERR_BAD_MODEL;
        }
        if (lseek(file_, 0, SEEK_SET) != 0 || read(file_, io_buffer_, kIoBytes) != static_cast<ssize_t>(kIoBytes))
        {
            return STT_ERR_IO;
        }
        if (!HeaderIsValid(io_buffer_))
        {
            return STT_ERR_BAD_MODEL;
        }

        resident_ = static_cast<uint8_t *>(port::Alloc(port::Memory::Psram, kResidentBytes));
        for (int i = 0; i < 2; i++)
        {
            slots_[i].data = static_cast<uint8_t *>(port::Alloc(port::Memory::Psram, kSlotBytes[i]));
            slots_[i].group = kGroupNone;
        }
        if (resident_ == nullptr || slots_[0].data == nullptr || slots_[1].data == nullptr)
        {
            return STT_ERR_NO_PSRAM;
        }
        if (!Read(GroupStart(kGroupResident), resident_, GroupBytes(kGroupResident)))
        {
            return STT_ERR_IO;
        }

        request_ = port::CreateSemaphore();
        done_ = port::CreateSemaphore();
        if (request_ == nullptr || done_ == nullptr)
        {
            return STT_ERR_NO_SRAM;
        }
        // One step above the helper: it mostly waits for the card, and keeping the card
        // busy is what hides the loading time
        reader_ = port::StartTask([](void *self)
                                  { static_cast<ModelStore *>(self)->Reader(); },
                                  this, "stt_read", kReaderStack, config.helper_priority + 1, config.helper_core);
        return reader_ != nullptr ? STT_OK : STT_ERR_NO_TASK;
    }

    void ModelStore::Close(void)
    {
        if (reader_ != nullptr)
        {
            WaitPending();
            request_group_ = kGroupNone;
            port::Give(request_);
            port::JoinTask(reader_);
            reader_ = nullptr;
        }
        port::DeleteSemaphore(request_);
        port::DeleteSemaphore(done_);
        request_ = done_ = nullptr;
        for (Slot &slot : slots_)
        {
            port::Free(slot.data);
            slot = Slot{};
        }
        port::Free(resident_);
        resident_ = nullptr;
        port::Free(io_buffer_);
        io_buffer_ = nullptr;
        if (file_ >= 0)
        {
            close(file_);
            file_ = -1;
        }
        if (mapping_ != nullptr)
        {
            port::Unmap(mapping_);
            mapping_ = nullptr;
        }
        mapped_ = nullptr;
    }

    size_t ModelStore::ReaderStackFree(void) const
    {
        return reader_ != nullptr ? port::TaskStackFree(reader_) : SIZE_MAX;
    }

    // Reads whole sectors through the DMA buffer: the SD driver would otherwise transfer
    // into PSRAM one sector at a time.
    bool ModelStore::Read(const uint32_t offset, uint8_t *destination, size_t size)
    {
        const uint32_t position{kFlashMetaPartitionSize + offset};
        size_t skip{position % kSector};
        if (lseek(file_, position - skip, SEEK_SET) != static_cast<off_t>(position - skip))
        {
            return false;
        }
        while (size > 0)
        {
            const ssize_t n{read(file_, io_buffer_, kIoBytes)};
            if (n <= static_cast<ssize_t>(skip))
            {
                return false;
            }
            const size_t usable{std::min(static_cast<size_t>(n) - skip, size)};
            std::memcpy(destination, io_buffer_ + skip, usable);
            destination += usable;
            size -= usable;
            skip = 0;
            if (size > 0 && n != static_cast<ssize_t>(kIoBytes))
            {
                return false;
            }
        }
        return true;
    }

    void ModelStore::Reader(void)
    {
        while (true)
        {
            port::Take(request_);
            const int group{request_group_};
            if (group == kGroupNone)
            {
                return;
            }
            request_ok_ = Read(GroupStart(group), SlotFor(group).data, GroupBytes(group));
            port::Give(done_);
        }
    }

    // Consecutive groups are in different slots
    ModelStore::Slot &ModelStore::SlotFor(const int group) { return slots_[group % 2]; }

    void ModelStore::WaitPending(void)
    {
        if (!pending_)
        {
            return;
        }
        const int64_t start{port::NowUs()};
        port::Take(done_);
        wait_us += port::NowUs() - start;
        pending_ = false;
        SlotFor(request_group_).group = request_ok_ ? request_group_ : kGroupNone;
    }

    void ModelStore::Prefetch(const int group)
    {
        if (mapped_ != nullptr || (pending_ && request_group_ == group))
        {
            return;
        }
        WaitPending();
        Slot &slot{SlotFor(group)};
        if (slot.group == group)
        {
            return;
        }
        slot.group = kGroupNone;
        request_group_ = group;
        pending_ = true;
        port::Give(request_);
    }

    void ModelStore::Acquire(const int group)
    {
        if (mapped_ != nullptr)
        {
            return;
        }
        Prefetch(group);
        if (pending_ && request_group_ == group)
        {
            WaitPending();
        }
        if (SlotFor(group).group != group && error_ == STT_OK)
        {
            error_ = STT_ERR_IO;
        }
    }

    const uint8_t *ModelStore::Tensor(const uint32_t id, const uint8_t type, uint8_t *shift, const uint32_t **shape, uint32_t *dims)
    {
        uint32_t layer;
        const TensorSpec &spec{Spec(id, &layer)};
        const uint32_t offset{spec.offset + layer * kLayerBytes};
        const uint8_t *header;
        if (mapped_ != nullptr)
        {
            header = mapped_ + offset;
        }
        else if (offset >= kResidentStart)
        {
            header = resident_ + (offset - kResidentStart);
        }
        else
        {
            const int group{offset < kLayerStart ? static_cast<int>(kGroupPreEncode) : offset >= kDecoderStart ? static_cast<int>(kGroupDecoder)
                                                                                                                  : static_cast<int>(kGroupLayer0 + layer)};
            header = SlotFor(group).data + (offset - GroupStart(group));
        }

        // Header: type, dims, shape[4], stride[4], shift, element count, quantized
        *shift = header[34];
        const uint8_t max_shift = type == kInt8 ? 7 : type == kInt32 ? 14
                                                                     : 0;
        if (type != spec.type || header[0] != spec.type || header[1] != spec.dims ||
            std::memcmp(header + 2, spec.shape, spec.dims * sizeof(uint32_t)) != 0 || *shift > max_shift)
        {
            *shift = 0;
            if (error_ == STT_OK)
            {
                error_ = STT_ERR_BAD_MODEL;
            }
        }
        *shape = spec.shape;
        *dims = spec.dims;
        // Data starts at the next multiple of 16; headers begin at one
        constexpr uint32_t kDataOffset{48};
        return header + kDataOffset;
    }

} // namespace speech

namespace tlib::flash
{

    template <typename dtype>
    TensorView<dtype> MapTensor(const uint32_t tensor_id)
    {
        constexpr uint8_t type = std::is_same_v<dtype, int8_t> ? speech::kInt8 : std::is_same_v<dtype, int32_t> ? speech::kInt32
                                                                                                             : speech::kFloat32;
        uint8_t shift;
        const uint32_t *shape;
        uint32_t n_dims;
        const uint8_t *data{speech::g_model.Tensor(tensor_id, type, &shift, &shape, &n_dims)};
        Dims dims, strides;
        dims.resize(n_dims);
        strides.resize(n_dims);
        uint32_t stride{1};
        for (uint32_t i = n_dims; i-- > 0;)
        {
            dims.at(i) = shape[i];
            strides.at(i) = stride;
            stride *= shape[i];
        }
        return TensorView<dtype>(dims, strides, reinterpret_cast<const dtype *>(data), shift, type != speech::kFloat32);
    }

    template TensorView<int8_t> MapTensor<int8_t>(const uint32_t);
    template TensorView<int32_t> MapTensor<int32_t>(const uint32_t);
    template TensorView<float> MapTensor<float>(const uint32_t);

} // namespace tlib::flash
