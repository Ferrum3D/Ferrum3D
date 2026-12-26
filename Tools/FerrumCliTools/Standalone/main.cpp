#include <FerrumCli/Main.h>
#include <FerrumCliTools/Commands.h>
#include <FerrumCliTools/Reflection.gen.h>

//! The engine's ferrum: the asset and development commands and the editor, for projects that have no gameplay code.
int main(const int argc, const char** argv)
{
    FE::CallLinkerAnchor_FerrumCliTools();

    FE::FerrumCli::ProjectDescriptor project;
    FE::FerrumCli::LinkTools(project);
    return FE::FerrumCli::Main(argc, argv, project);
}
