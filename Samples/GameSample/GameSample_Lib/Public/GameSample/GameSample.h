#pragma once
#include <FerrumCli/Main.h>

namespace FE::GameSample
{
    //! @brief The sample's game; the entry point adds the development tools and the editor in development builds.
    [[nodiscard]] FerrumCli::ProjectDescriptor DescribeProject();

    //! @brief The game application, which a project replaces with one that registers its gameplay systems and services.
    GameFramework::Application* CreateGame(FerrumCli::LaunchContext& context);
} // namespace FE::GameSample
