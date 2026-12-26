#pragma once
#include <Framework/Entities/Base.h>

namespace FE::Framework
{
    //! @brief World-owned ownership group, not a simulation boundary.
    struct EntityRegistry final
    {
        //! Exclude this runtime ownership group from world snapshots.
        void SetTransient(const bool transient)
        {
            m_transient = transient;
        }

        [[nodiscard]] bool IsTransient() const
        {
            return m_transient;
        }

        [[nodiscard]] EntityWorld& GetWorld() const
        {
            return *m_world;
        }

        //! @brief Return the reserved world-local runtime ID used to reject commands for removed registries.
        [[nodiscard]] uint32_t GetID() const
        {
            return m_id;
        }

        //! @brief Persistent ownership key used by world definitions and snapshots.
        [[nodiscard]] Uuid GetKey() const
        {
            return m_key;
        }

    private:
        friend EntityWorld;
        friend struct EntityLifecycle;
        friend struct EntityMaterializer;

        EntityWorld* m_world;
        const uint32_t m_id;
        bool m_unloading = false;
        bool m_transient = false;
        const Uuid m_key;

        EntityRegistry(EntityWorld& world, const uint32_t id, const Uuid key)
            : m_world(&world)
            , m_id(id)
            , m_key(key)
        {
        }
    };
} // namespace FE::Framework
