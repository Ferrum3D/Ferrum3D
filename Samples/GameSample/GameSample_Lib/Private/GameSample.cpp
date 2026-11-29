#include <Framework/Entities/EntityCommandList.h>
#include <GameFramework/Components/CameraComponent.h>
#include <GameFramework/Components/TransformComponents.h>
#include <GameSample/GameSample.h>
#include <GameSample/Parsing.h>
#include <GameSample/RenderingControls.h>

namespace FE::GameSample
{
    namespace
    {
        const IO::AssetID kWorldAssetId("AAA69126-4427-4055-B1C4-04013AAE10A0");


        //! Places the camera of benchmark runs: --camera x,y,z,pitch,yaw with angles in degrees.
        struct CameraOverride final
        {
            Transform m_transform = Transform::Identity();
            bool m_isPending = false;

            void Parse(const Options& options)
            {
                if (!options.m_camera)
                    return;

                float values[5];
                if (!ParseFloats(options.m_camera.Get(), values))
                {
                    Logger::LogWarning("--camera expects x,y,z,pitch,yaw with angles in degrees");
                    return;
                }

                constexpr float kRadiansPerDegree = Constants::kPI / 180.0f;
                const Quaternion yaw = Quaternion::RotationY(values[4] * kRadiansPerDegree);
                const Quaternion pitch = Quaternion::RotationX(values[3] * kRadiansPerDegree);
                m_transform = Transform::Create(Vector3(values[0], values[1], values[2]), Math::Normalize(yaw * pitch), 1.0f);
                m_isPending = true;
            }

            //! Replaces the transform of the first active camera once the world has one.
            void Apply(Framework::EntityWorld& world)
            {
                if (!m_isPending)
                    return;

                world.TraverseRoots([this, &world](Framework::Entity& entity) {
                    if (!entity.IsActive() || !entity.FindComponent<const GameFramework::CameraComponent>())
                        return true;

                    Framework::EntityCommandList commands(world);
                    commands.ReplaceComponent(entity.GetID(), GameFramework::TransformComponent{ m_transform });
                    world.Submit(std::move(commands));
                    m_isPending = false;
                    return false;
                });
            }
        };


        struct GameSampleApplication final : public GameFramework::Application
        {
            RenderingControls m_controls;
            CameraOverride m_cameraOverride;

        protected:
            void DrawImGuiWindows() override
            {
                m_cameraOverride.Apply(GetWorld());
                m_controls.Draw(GetWorld());
            }
        };


        void ReportSmoke(GameFramework::Application& application)
        {
            RenderingControls::LogCullingStats(application.GetWorld());
        }
    } // namespace


    FerrumCli::ProjectDescriptor DescribeProject()
    {
        FerrumCli::ProjectDescriptor project;
        project.m_name = "Ferrum3D - Game Sample";
        project.m_editorName = "Ferrum3D - Game Sample Editor";
        project.m_assetDirectory = FE_GAME_ASSET_DIRECTORY;
        // Editor fonts and ImGui settings use paths relative to the sample build directory.
        project.m_runtimeDirectory = FE_GAME_RUNTIME_DIRECTORY;
        project.m_world = kWorldAssetId;
        project.m_createGame = &CreateGame;
        project.m_reportSmoke = &ReportSmoke;
        return project;
    }


    GameFramework::Application* CreateGame(FerrumCli::LaunchContext& context)
    {
        const Options& options = *context.m_command.GetExtension<Options>();
        auto* application = Memory::DefaultNew<GameSampleApplication>();
        application->m_cameraOverride.Parse(options);
        application->m_controls.Configure(options);
        return application;
    }
} // namespace FE::GameSample
