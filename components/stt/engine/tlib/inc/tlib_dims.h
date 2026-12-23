// LumiOS addition: fixed-capacity replacement for std::vector<uint32_t> shapes and
// strides, so that running the model never touches malloc().
#ifndef TLIB_DIMS_H_
#define TLIB_DIMS_H_

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <initializer_list>

namespace tlib
{

    class Dims
    {
    public:
        static constexpr size_t kMax{4};

        constexpr Dims(void) = default;

        constexpr Dims(std::initializer_list<uint32_t> values)
        {
            assert(values.size() <= kMax);
            for (const uint32_t v : values)
            {
                data_[size_++] = v;
            }
        }

        constexpr size_t size(void) const { return size_; }
        constexpr void resize(const size_t size)
        {
            assert(size <= kMax);
            size_ = size;
        }
        constexpr uint32_t &at(const size_t i)
        {
            assert(i < size_);
            return data_[i];
        }
        constexpr const uint32_t &at(const size_t i) const
        {
            assert(i < size_);
            return data_[i];
        }
        constexpr uint32_t *begin(void) { return data_; }
        constexpr uint32_t *end(void) { return data_ + size_; }
        constexpr const uint32_t *begin(void) const { return data_; }
        constexpr const uint32_t *end(void) const { return data_ + size_; }

        constexpr void insert(const uint32_t *position, const uint32_t value)
        {
            assert(size_ < kMax);
            const size_t index = position - data_;
            for (size_t i = size_; i > index; i--)
            {
                data_[i] = data_[i - 1];
            }
            data_[index] = value;
            size_++;
        }

        constexpr void erase(const uint32_t *position)
        {
            for (size_t i = position - data_; i + 1 < size_; i++)
            {
                data_[i] = data_[i + 1];
            }
            size_--;
        }

    private:
        uint32_t data_[kMax]{};
        size_t size_{0};
    };

} // tlib

#endif
