#pragma once
#include <DevTools/Command.h>
#include <festd/vector.h>

namespace FE::Commands
{
    //! @brief Selected entities by UUID; changes are soft ops that do not make documents dirty.
    struct SelectionDocument final
    {
        [[nodiscard]] festd::span<const Uuid> GetSelection() const
        {
            return { m_entities.data(), m_entities.size() };
        }

        //! @brief The most recently selected entity, or null.
        [[nodiscard]] Uuid GetPrimary() const
        {
            return m_entities.empty() ? Uuid::kNull : m_entities.back();
        }

        [[nodiscard]] bool IsSelected(Uuid entity) const;

        void Set(Context& context, festd::span<const Uuid> entities);
        void Write(festd::span<const Uuid> entities);

    private:
        festd::vector<Uuid> m_entities;
    };
} // namespace FE::Commands
