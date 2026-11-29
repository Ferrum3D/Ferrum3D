#include <Editor/Application.h>
#include <GameFramework/Components/MeshComponent.h>
#include <GameSample/Editor.h>
#include <GameSample/RenderingControls.h>
#include <imgui.h>

namespace FE::GameSample
{
    namespace
    {
        struct GameSampleEditorApplication final : public Editor::Application
        {
            RenderingControls m_controls;
            bool m_isSmokeRun = false;
            bool m_smokePickRequested = false;
            bool m_renderingWindowVisible = false;

        protected:
            void DrawGameEditorMenu() override
            {
                if (ImGui::BeginMenu("Game"))
                {
                    ImGui::MenuItem("Rendering controls", nullptr, &m_renderingWindowVisible);
                    ImGui::EndMenu();
                }
            }

            void DrawGameEditorWindows() override
            {
                m_controls.Draw(GetWorld(), m_renderingWindowVisible);
                if (!m_isSmokeRun || m_smokePickRequested)
                    return;

                GetWorld().TraverseRoots([this](Framework::Entity& entity) {
                    if (entity.IsActive() && entity.FindComponent<const GameFramework::MeshComponent>())
                    {
                        Select(entity.GetID());
                        m_smokePickRequested = Pick(Vector2(0.5f, 0.5f));
                        return false;
                    }

                    return true;
                });
            }
        };
    } // namespace


    GameFramework::Application* CreateEditor(FerrumCli::LaunchContext& context)
    {
        auto* application = Memory::DefaultNew<GameSampleEditorApplication>();
        application->m_controls.Configure(*context.m_command.GetExtension<Options>());
        application->m_isSmokeRun = static_cast<bool>(context.m_command.GetExtension<FerrumCli::LaunchOptions>()->m_smoke);
        return application;
    }
} // namespace FE::GameSample
