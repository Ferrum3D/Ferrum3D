#include <FerrumCli/Main.h>
#include <FerrumCliTools/Commands.h>

//! The engine's ferrum: the asset and development commands without a project, for samples that have no gameplay code.
int main(const int argc, const char** argv)
{
    FE::FerrumCli::LinkTools();
    return FE::FerrumCli::Main(argc, argv, {});
}
