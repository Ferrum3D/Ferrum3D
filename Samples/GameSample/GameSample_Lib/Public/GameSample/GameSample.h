#pragma once
#include <FerrumCli/Main.h>

namespace FE::GameSample
{
    //! @brief Command line options of the sample's game and editor.
    struct FE_META(Cli::Extends::Of<FerrumCli::Launch>() + Cli::Description("Game sample options")) Options final
        : public Cli::Extension
    {
        FE_RTTI("CAF161E3-6D0A-40DA-B303-FFAF0C6686D7");
        FE_RTTI_Reflect();

        FE_META(Cli::Description("Place the camera of the game, with angles in degrees") + Cli::ValueName("x,y,z,pitch,yaw"))
        Cli::Option m_camera;
        FE_META(Cli::Description("Place the Rendering window outside the main window"))
        Cli::Flag m_detachDebugWindow;
        FE_META(Cli::Description("Disable instance and meshlet occlusion culling"))
        Cli::Flag m_noOcclusionCulling;
        FE_META(Cli::Description("Disable LOD selection"))
        Cli::Flag m_noLodSelection;
        FE_META(Cli::Description("Shadow rays per pixel and the shadow map samples along each") + Cli::ValueName("rays,samples"))
        Cli::Option m_shadowRays;
        FE_META(Cli::Description("Shadow levels added beyond the output resolution when the view upscales")
                + Cli::ValueName("levels"))
        Cli::Option m_shadowUpscaleBias;
        FE_META(Cli::Description("Largest distance in meters around a receiver that its shadow rays cross")
                + Cli::ValueName("radius"))
        Cli::Option m_shadowKernel;
        FE_META(Cli::Description("Debug mode of the camera views, e.g. lod") + Cli::ValueName("mode"))
        Cli::Option m_visibilityDebug;
    };


    //! @brief The sample's assets, world and game; the entry point adds the editor in development builds.
    [[nodiscard]] FerrumCli::ProjectDescriptor DescribeProject();

    GameFramework::Application* CreateGame(FerrumCli::LaunchContext& context);
} // namespace FE::GameSample
