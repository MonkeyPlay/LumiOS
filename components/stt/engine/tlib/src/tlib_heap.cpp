// Modified for LumiOS: the block list is a fixed array instead of std::list (no malloc
// while the model runs), pools can be detached again, SRAM requests that do not fit are
// served from PSRAM, and the console output was removed.
#include "tlib_heap.h"

#include <cassert>

#include <stt_engine_config.h>

namespace tlib::heap
{

    namespace
    {

        constexpr size_t AlignSize(const size_t size)
        {
            return (size + kHeapAlignment - 1) / kHeapAlignment * kHeapAlignment;
        }

        struct Block
        {
            uint8_t *begin;
            uint8_t *end;
        };

        class Heap
        {
        public:
            void Initialize(uint8_t *buffer, const size_t buffer_size)
            {
                assert(reinterpret_cast<uintptr_t>(buffer) % kHeapAlignment == 0);
                buffer_ = buffer;
                buffer_size_ = buffer_size;
                n_blocks_ = 0;
                max_usage_ = 0;
            }

            size_t MaxUsage(void) const { return max_usage_; }

            // First fit. Blocks are kept sorted by address.
            void *Allocate(size_t size)
            {
                size = AlignSize(size);
                if (buffer_ == nullptr || size == 0 || n_blocks_ >= kHeapMaxBlocks)
                {
                    return nullptr;
                }
                uint8_t *gap{buffer_};
                for (size_t i = 0; i <= n_blocks_; i++)
                {
                    uint8_t *gap_end{i < n_blocks_ ? blocks_[i].begin : buffer_ + buffer_size_};
                    if (static_cast<size_t>(gap_end - gap) >= size)
                    {
                        for (size_t j = n_blocks_; j > i; j--)
                        {
                            blocks_[j] = blocks_[j - 1];
                        }
                        blocks_[i] = Block{gap, gap + size};
                        n_blocks_++;
                        const size_t usage = gap + size - buffer_;
                        if (usage > max_usage_)
                        {
                            max_usage_ = usage;
                        }
                        return gap;
                    }
                    if (i < n_blocks_)
                    {
                        gap = blocks_[i].end;
                    }
                }
                return nullptr;
            }

            void Free(const void *buffer)
            {
                for (size_t i = 0; i < n_blocks_; i++)
                {
                    if (blocks_[i].begin == buffer)
                    {
                        for (size_t j = i + 1; j < n_blocks_; j++)
                        {
                            blocks_[j - 1] = blocks_[j];
                        }
                        n_blocks_--;
                        return;
                    }
                }
            }

            size_t LargestFree(void) const
            {
                size_t largest{0};
                const uint8_t *gap{buffer_};
                for (size_t i = 0; i <= n_blocks_; i++)
                {
                    const uint8_t *gap_end{i < n_blocks_ ? blocks_[i].begin : buffer_ + buffer_size_};
                    if (static_cast<size_t>(gap_end - gap) > largest)
                    {
                        largest = gap_end - gap;
                    }
                    if (i < n_blocks_)
                    {
                        gap = blocks_[i].end;
                    }
                }
                return largest / kHeapAlignment * kHeapAlignment;
            }

            bool Contains(const void *buffer) const
            {
                return buffer_ != nullptr && buffer >= buffer_ && buffer < buffer_ + buffer_size_;
            }

        private:
            uint8_t *buffer_{nullptr};
            size_t buffer_size_{0};
            Block blocks_[kHeapMaxBlocks]{};
            size_t n_blocks_{0};
            size_t max_usage_{0};
        };

        Heap sram_{}, psram_{};

        Heap &Get(const Type heap_type)
        {
            return heap_type == Type::SRAM ? sram_ : psram_;
        }

    } // namespace

    void Initialize(uint8_t *sram_heap_buffer, const size_t sram_heap_size, uint8_t *psram_heap_buffer, const size_t psram_heap_size)
    {
        sram_.Initialize(sram_heap_buffer, sram_heap_size);
        psram_.Initialize(psram_heap_buffer, psram_heap_size);
    }

    void Deinitialize(void)
    {
        sram_.Initialize(nullptr, 0);
        psram_.Initialize(nullptr, 0);
    }

    size_t MaxUsage(const Type heap_type)
    {
        return Get(heap_type).MaxUsage();
    }

    size_t LargestFree(const Type heap_type)
    {
        return Get(heap_type).LargestFree();
    }

    void *Allocate(const Type heap_type, size_t size)
    {
        if (heap_type == Type::SRAM)
        {
            void *const buffer = sram_.Allocate(size);
            if (buffer != nullptr)
            {
                return buffer;
            }
        }
        return psram_.Allocate(size);
    }

    void Free(void *buffer)
    {
        if (sram_.Contains(buffer))
        {
            sram_.Free(buffer);
        }
        else
        {
            psram_.Free(buffer);
        }
    }

    Type Locate(const void *buffer)
    {
        if (sram_.Contains(buffer))
        {
            return Type::SRAM;
        }
        return psram_.Contains(buffer) ? Type::PSRAM : Type::UNKNOWN;
    }

} // tlib::heap
