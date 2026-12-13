#include <GameSample/GameSample.h>

namespace FE::GameSample
{
    FerrumCli::ProjectDescriptor DescribeProject()
    {
        FerrumCli::ProjectDescriptor project;
        project.m_createGame = &CreateGame;
        return project;
    }


    GameFramework::Application* CreateGame(FerrumCli::LaunchContext&)
    {
        return Memory::DefaultNew<GameFramework::Application>();
    }
} // namespace FE::GameSample
