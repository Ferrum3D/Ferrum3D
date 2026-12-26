#include <Core/IO/Assets.h>

namespace FE::IO::Internal
{
    const void* AssetBase::FindObject(const Rtti::TypeID expectedTypeId) const
    {
        if (m_record == nullptr)
            return nullptr;

        const void* object = m_record->m_object.load(std::memory_order_acquire);
        return object && m_record->m_typeId == expectedTypeId ? object : nullptr;
    }


    AssetState AssetBase::GetState(const Rtti::TypeID expectedTypeId) const
    {
        if (m_record == nullptr)
            return AssetState::kFailed;

        const AssetState state = m_record->m_state.load(std::memory_order_acquire);
        if (state == AssetState::kReady && m_record->m_typeId != expectedTypeId)
            return AssetState::kFailed;

        return state;
    }


    festd::string_view AssetBase::GetError(const Rtti::TypeID expectedTypeId) const
    {
        if (GetState(expectedTypeId) != AssetState::kFailed || m_record == nullptr)
            return {};

        // Other users of the asset may expect its actual type, so a mismatch is not an error of the asset itself.
        if (m_record->m_state.load(std::memory_order_acquire) == AssetState::kReady)
            return "the asset has a different type than requested";

        return m_record->m_error;
    }
} // namespace FE::IO::Internal
