#pragma once
#include <Core/IO/IStream.h>
#include <Core/Logging/Trace.h>

namespace FE::IO
{
    //! @brief Base of stream implementations.
    struct StreamBase : public IStream
    {
        FE_RTTI("2F74FF8D-4D81-44BE-962A-9D30669E03C8");

        ~StreamBase() override = default;

        bool WriteAllowed() const override
        {
            return IsWriteAllowed(GetOpenMode());
        }

        bool ReadAllowed() const override
        {
            return IsReadAllowed(GetOpenMode());
        }

        size_t WriteFromStream(IStream* stream, const size_t size) override
        {
            FE_Assert(stream != nullptr);
            FE_Assert(stream->ReadAllowed(), "Source stream was write-only");
            FE_Assert(WriteAllowed(), "Destination stream was read-only");
            FE_Assert(stream != this, "Destination and source streams are the same");

            std::byte tempBuffer[512];
            size_t result = 0;

            while (result < size)
            {
                const size_t readSize = stream->ReadToBuffer(tempBuffer, Math::Min(size - result, sizeof(tempBuffer)));
                if (readSize == 0)
                    break;

                const size_t writtenSize = WriteFromBuffer(tempBuffer, readSize);
                result += writtenSize;
                if (writtenSize != readSize)
                    break;
            }

            return result;
        }

        void FlushWrites() override {}

        FileStats GetStats() const override
        {
            FE_Assert(false, "Not supported");
            return {};
        }
    };


    //! @brief Base of streams with a write buffer.
    struct BufferedStream : public StreamBase
    {
        FE_RTTI("CCAD9E96-A9C7-4543-9414-1A0E00E8D5B6");

        BufferedStream(const BufferedStream&) = delete;
        BufferedStream& operator=(const BufferedStream&) = delete;

        BufferedStream(BufferedStream&& other) noexcept
        {
            swap(*this, other);
        }

        BufferedStream& operator=(BufferedStream&& other) noexcept
        {
            swap(*this, other);
            return *this;
        }

        ~BufferedStream() override
        {
            if (m_buffer)
            {
                m_bufferAllocator->deallocate(m_buffer, m_bufferCapacity, Memory::kDefaultAlignment);
                m_buffer = nullptr;
            }
        }

        //! @brief Set the size of the buffer in bytes. Must be called before the buffer is allocated.
        void SetBufferSize(const size_t byteSize)
        {
            if (m_buffer != nullptr && m_bufferCapacity != byteSize)
            {
                FlushWrites();
                m_bufferAllocator->deallocate(m_buffer, m_bufferCapacity, Memory::kDefaultAlignment);
                m_buffer = nullptr;
            }

            FE_Assert(m_bufferPosition == 0);
            m_bufferCapacity = byteSize;
        }

        //! @brief Allocate the buffer if it was not allocated yet.
        void EnsureBufferAllocated()
        {
            if (m_buffer == nullptr && m_bufferCapacity > 0)
                m_buffer = Memory::AllocateArray<std::byte>(m_bufferAllocator, m_bufferCapacity, Memory::kDefaultAlignment);
        }

        //! @brief Set the allocator of the buffer. Must be called before the buffer is allocated.
        void SetBufferAllocator(std::pmr::memory_resource* pBufferAllocator)
        {
            FE_Assert(m_buffer == nullptr, "Buffer already allocated");

            if (pBufferAllocator == nullptr)
                pBufferAllocator = std::pmr::get_default_resource();
            m_bufferAllocator = pBufferAllocator;
        }

        size_t WriteFromBuffer(const void* buffer, const size_t byteSize) final
        {
            EnsureBufferAllocated();

            if (m_bufferPosition + byteSize > m_bufferCapacity)
                FlushWrites();

            if (byteSize > m_bufferCapacity)
                return WriteImpl(buffer, byteSize);

            memcpy(m_buffer + m_bufferPosition, buffer, byteSize);
            m_bufferPosition += byteSize;
            return byteSize;
        }

        void FlushWrites() override
        {
            if (m_bufferPosition > 0)
            {
                const size_t bytesWritten = WriteImpl(m_buffer, m_bufferPosition);
                FE_Assert(bytesWritten == m_bufferPosition);
                m_bufferPosition = 0;
            }
        }

        friend void swap(BufferedStream& lhs, BufferedStream& rhs) noexcept
        {
            festd::swap(lhs.m_bufferAllocator, rhs.m_bufferAllocator);
            festd::swap(lhs.m_buffer, rhs.m_buffer);
            festd::swap(lhs.m_bufferCapacity, rhs.m_bufferCapacity);
            festd::swap(lhs.m_bufferPosition, rhs.m_bufferPosition);
        }

    protected:
        std::pmr::memory_resource* m_bufferAllocator = nullptr;
        std::byte* m_buffer = nullptr;
        size_t m_bufferCapacity = 4 * 1024;
        size_t m_bufferPosition = 0;

        explicit BufferedStream(std::pmr::memory_resource* pBufferAllocator)
        {
            SetBufferAllocator(pBufferAllocator);
        }

        virtual size_t WriteImpl(const void* buffer, size_t byteSize) = 0;
    };
} // namespace FE::IO
