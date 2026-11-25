#ifndef OPENMW_COMPONENTS_MULTIPLAYER_PROTOCOL_CODEC_H
#define OPENMW_COMPONENTS_MULTIPLAYER_PROTOCOL_CODEC_H

#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

namespace Multiplayer::Protocol
{
    // The wire format is little-endian, as is every platform OpenMW ships on
    static_assert(std::endian::native == std::endian::little);

    /// Also thrown for leftover bytes. Drop the message, and for a client the connection.
    class DecodeError : public std::runtime_error
    {
    public:
        using std::runtime_error::runtime_error;
    };

    class Writer
    {
    public:
        template <class T>
        void write(T value)
        {
            static_assert(std::is_arithmetic_v<T>);
            const auto* bytes = reinterpret_cast<const std::byte*>(&value);
            mBytes.insert(mBytes.end(), bytes, bytes + sizeof(T));
        }

        void writeString(const std::string& value)
        {
            if (value.size() > 0xffff)
                throw std::length_error("string too long for the wire format");
            write(static_cast<std::uint16_t>(value.size()));
            const auto* bytes = reinterpret_cast<const std::byte*>(value.data());
            mBytes.insert(mBytes.end(), bytes, bytes + value.size());
        }

        void writeBlob(const std::vector<std::byte>& value)
        {
            write(static_cast<std::uint32_t>(value.size()));
            mBytes.insert(mBytes.end(), value.begin(), value.end());
        }

        const std::vector<std::byte>& bytes() const { return mBytes; }
        std::vector<std::byte> take() { return std::move(mBytes); }

    private:
        std::vector<std::byte> mBytes;
    };

    /// Every read either succeeds or throws DecodeError
    class Reader
    {
    public:
        explicit Reader(std::span<const std::byte> bytes)
            : mBytes(bytes)
        {
        }

        template <class T>
        T read()
        {
            static_assert(std::is_arithmetic_v<T>);
            need(sizeof(T));
            T value;
            std::memcpy(&value, mBytes.data() + mOffset, sizeof(T));
            mOffset += sizeof(T);
            if constexpr (std::is_floating_point_v<T>)
            {
                if (!std::isfinite(value))
                    throw DecodeError("non-finite number");
            }
            return value;
        }

        std::string readString(std::size_t maxLength)
        {
            const auto length = read<std::uint16_t>();
            if (length > maxLength)
                throw DecodeError("string too long");
            need(length);
            std::string value(reinterpret_cast<const char*>(mBytes.data() + mOffset), length);
            mOffset += length;
            return value;
        }

        std::vector<std::byte> readBlob(std::size_t maxLength)
        {
            const auto length = read<std::uint32_t>();
            if (length > maxLength)
                throw DecodeError("blob too long");
            need(length);
            std::vector<std::byte> value(mBytes.begin() + mOffset, mBytes.begin() + mOffset + length);
            mOffset += length;
            return value;
        }

        /// Checked before anything is allocated
        std::size_t readCount(std::size_t maxCount)
        {
            const auto count = read<std::uint16_t>();
            if (count > maxCount)
                throw DecodeError("list too long");
            return count;
        }

        void expectEnd() const
        {
            if (mOffset != mBytes.size())
                throw DecodeError("trailing bytes");
        }

    private:
        void need(std::size_t count) const
        {
            if (mBytes.size() - mOffset < count)
                throw DecodeError("truncated message");
        }

        std::span<const std::byte> mBytes;
        std::size_t mOffset = 0;
    };
}

#endif
