#include <FerrumCli/Main.h>
#include <GameSample/GameSample.h>
#include <GameSample/Reflection.gen.h>

#if FE_DEVELOPMENT
#    include <FerrumCliTools/Commands.h>
#    include <GameSample/Editor.h>
#endif

//! The sample's ferrum: runs the game by default, and in development builds also the editor and the asset commands.
int main(const int argc, const char** argv)
{
    FE::CallLinkerAnchor_GameSample();
    FE::FerrumCli::ProjectDescriptor project = FE::GameSample::DescribeProject();
#if FE_DEVELOPMENT
    FE::FerrumCli::LinkTools();
    project.m_createEditor = &FE::GameSample::CreateEditor;
#endif

    return FE::FerrumCli::Main(argc, argv, project);
}
