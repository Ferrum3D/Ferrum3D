#include <Core/Env/Environment.h>
#include <Core/RTTI/Reflection.h>
#include <GameFramework/Reflection.gen.h>

// Deliberately reference no reflected type, constructor or system function. The anchor of GameFramework is the only reference to
// the modules, so it must also keep the types of the modules that GameFramework links.
int main(int argc, const char** argv)
{
    FE::CallLinkerAnchor_GameFramework();

    FE::Env::ApplicationInfo info;
    info.m_name = "GameFrameworkReflectionLinkTests";
    FE::Env::Init(info, argc, argv);
    const char* names[] = { "FE::GameFramework::TransformationSystem",
                            "FE::GameFramework::CameraSystem",
                            "FE::GameFramework::MeshSystem",
                            "FE::GameFramework::MeshComponent",
                            "FE::GameFramework::WorldStreamingService",
                            "FE::GameFramework::WorldGraphicsSceneService",
                            "FE::GameFramework::PhysicsSystem",
                            "FE::GameFramework::PhysicsBodyComponent",
                            "FE::GameFramework::PhysicsShapeAsset",
                            "FE::GameFramework::WorldPhysicsService",
                            "FE::Framework::EntityWorldAsset",
                            "FE::Input::WorldInputService",
                            "FE::Graphics::GlobalLightingParameters",
                            "FE::Graphics::SkyAtmosphereParameters",
                            "FE::Graphics::GlobalLightingSceneModule" };
    int32_t exitCode = 0;
    for (const char* name : names)
    {
        if (!FE::Rtti::TypeRegistry::FindType(name))
            exitCode = 1;
    }

    FE::Env::Shutdown();
    return exitCode;
}
