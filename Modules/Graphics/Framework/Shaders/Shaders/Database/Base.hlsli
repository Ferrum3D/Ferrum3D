#pragma once
#include <Shaders/Database/Base.h>

namespace DB
{
    template<typename T, uint32_t TOffset>
    struct ElementHandle
    {
        BufferPointer m_ptr;

        void Setup(BufferPointer page, const uint32_t localRowIndex)
        {
            m_ptr.SetDeviceAddress(page.GetDeviceAddress() + TOffset + localRowIndex * sizeof(T));
        }

        //! The row usually differs between the lanes of a wave.
        T Get() FE_CONST
        {
            return m_ptr.ReadNonUniform<T>(0);
        }
    };
} // namespace DB
