#pragma once
#include <Framework/Entities/EntityWorld.h>
#include <GameFramework/Phases.h>

namespace FE::GameFramework
{
    struct PostProcessSystem final : public Framework::WorldSystem
    {
        FE_RTTI("B267CB02-82F5-4DFB-946A-7ADBFB259B5B");

        void Init(Framework::EntityWorld& world) override;
        void Update(Framework::EntityUpdateContext& context) override;

    private:
        Framework::ChangeCursor m_changes;
        Framework::ChangeCursor m_transformChanges;
    };
} // namespace FE::GameFramework
