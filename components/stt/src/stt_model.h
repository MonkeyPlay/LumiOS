// Access to the tensors of model.bin, either memory-mapped or streamed from a file.
#pragma once

#include <cstddef>
#include <cstdint>

#include <stt.h>

#include "stt_port.h"

namespace speech
{

    // The model is used in this order. A group is one contiguous range of the file.
    enum Group : int
    {
        kGroupPreEncode = 0,
        kGroupLayer0 = 1, // ... kGroupLayer0 + 15
        kGroupDecoder = 17,
        kGroupResident = 18, // position and mel tables, loaded once
        kGroupCount = 19,
        kGroupNone = -1,
    };

    class ModelStore
    {
    public:
        stt_err_t Open(const stt_config_t &config);
        void Close(void);

        // Extra memory for a file source
        static size_t FilePsram(void);
        static size_t FileSram(void);

        // SIZE_MAX without a file source
        size_t ReaderStackFree(void) const;

        // Starts loading a group in the background, waits for an earlier load first.
        // Nothing to do when memory-mapped.
        void Prefetch(int group);
        // Waits until the group can be read
        void Acquire(int group);

        // Data of a tensor whose group has been acquired. Always a valid pointer.
        const uint8_t *Tensor(uint32_t tensor_id, uint8_t type, uint8_t *shift, const uint32_t **shape, uint32_t *dims);

        // STT_OK, or the first problem since the last ClearError()
        stt_err_t Error(void) const { return error_; }
        void ClearError(void) { error_ = STT_OK; }

        int64_t wait_us{0}; // total time spent waiting for the file

    private:
        struct Slot
        {
            uint8_t *data{nullptr};
            int group{kGroupNone};
        };

        stt_err_t OpenFile(const stt_config_t &config);
        bool HeaderIsValid(const uint8_t *meta) const;
        bool Read(uint32_t offset, uint8_t *destination, size_t size);
        void WaitPending(void);
        Slot &SlotFor(int group);
        void Reader(void);

        const uint8_t *mapped_{nullptr};
        port::Mapping *mapping_{nullptr};

        int file_{-1};
        uint8_t *io_buffer_{nullptr};
        uint8_t *resident_{nullptr};
        Slot slots_[2];
        port::Task *reader_{nullptr};
        port::Semaphore *request_{nullptr}, *done_{nullptr};
        bool pending_{false};
        // Written before request_ is given, read by the reader after taking it
        int request_group_{kGroupNone};
        bool request_ok_{false};

        stt_err_t error_{STT_OK};
    };

    extern ModelStore g_model;

} // namespace speech
