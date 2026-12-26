#pragma once
#include <Framework/Entities/EntityComponentRegistry.h>

namespace FE::Framework
{
    //! @brief Loading state of an entity, allocated once its components need assets or are replaced.
    struct EntityResources final
    {
        //! @brief Asset that a component keeps loaded.
        struct RequiredAsset
        {
            Rtti::TypeID m_component;
            //! @brief Replacement that requires the asset, or zero for the stored component.
            uint64_t m_transition = 0;
            IO::AnyAsset m_asset;
        };

        struct Replacement
        {
            const EntityComponentInfo* m_info;
            void* m_data;
            uint64_t m_transition;
            ComponentStage m_stage = ComponentStage::kNone;
        };

        festd::vector<Replacement> m_replacements;
        festd::vector<RequiredAsset> m_assets;
    };
} // namespace FE::Framework
