#pragma once
#include <DevTools/History.h>

namespace FE::Commands::Ops
{
    //! Transaction header: source (u8), label.
    inline const Rtti::TypeID kTransaction{ "6E407851-7B0E-4606-80D7-CD0909C77109" };
    //! Entity UUID, component TypeID, value before, value after; absent values add or remove the component.
    inline const Rtti::TypeID kComponent{ "116C41E3-449E-417D-8952-D0BE7919F7AA" };
    //! Entity UUID, component TypeID, value path text, nested value before, nested value after.
    inline const Rtti::TypeID kComponentValue{ "2B7E1C55-0F3A-4D7E-9C41-6A8D2E5B3F90" };
    //! Kind (u8, EntitiesKind), registry key, root UUID, EntityCollection of the subtree.
    inline const Rtti::TypeID kEntities{ "F7950AA0-87F5-4A77-8BAB-6ACE735ADD67" };
    //! Entity UUID, name before, name after.
    inline const Rtti::TypeID kRename{ "FAB3D104-B1FB-439A-9A38-926257F4097B" };
    //! Entity UUID, parent before, parent after.
    inline const Rtti::TypeID kParent{ "D85D06FA-2009-49D1-AFD9-BF3FAD58E4A9" };
    //! Entity UUID, active before (u8), active after (u8).
    inline const Rtti::TypeID kActive{ "07FF47C9-EE61-4714-9C32-17D69E05778B" };
    //! Service TypeID, configuration before, configuration after.
    inline const Rtti::TypeID kService{ "3E57A005-E4C3-4C0A-9611-D0B26061E523" };
    //! Selection before, selection after; each is a count (u32) followed by UUIDs.
    inline const Rtti::TypeID kSelection{ "5584B72A-59E0-455F-BF9C-5A01A5DAC8F2" };


    enum class EntitiesKind : uint8_t
    {
        kCreated,
        kDestroyed,
    };
} // namespace FE::Commands::Ops
