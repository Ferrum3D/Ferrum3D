#pragma once
#include <DevTools/CommandHost.h>
#include <GameFramework/Services/WorldGraphicsSceneService.h>
#include <Graphics/Features/PostProcess/Exposure.h>
#include <Graphics/Features/PostProcess/PostProcess.h>
#include <imgui.h>

namespace FE::Commands
{
    //! @brief Development window of the world's rendering: the settings of its camera views, texture streaming, exposure and
    //! the statistics of the rendered camera view.
    //!
    //! Edits are commands of the host: rendering.set for the camera view settings and component.set for the camera's post
    //! processing, so agents and scripts change the same state.
    struct RenderingWindow final
    {
        explicit RenderingWindow(CommandHost& commands)
            : m_commands(&commands)
        {
        }

        //! @brief Show the view an application renders, e.g. the editor's viewport; null shows the first enabled camera view.
        //!
        //! The view must stay alive while it is set.
        void SetView(const Graphics::View* view)
        {
            m_view = view;
        }

        //! @brief Draw the window; open is cleared when it closes.
        void Draw(bool* open = nullptr);

        //! @brief Draw the frustum of frozen culling of the rendered view over the image of that view.
        void DrawFrozenFrustum(ImDrawList& drawList, ImVec2 origin, ImVec2 size) const;

    private:
        void DrawTextureStreaming();
        void DrawRenderingSettings(const GameFramework::WorldGraphicsSceneService& graphics, const Graphics::View* view) const;
        void DrawPostProcess(const Graphics::Scene& scene, const Graphics::View& view);

        //! Edits set the camera's component, the one owner of the view's global volume; CameraSystem extracts them.
        void DrawGlobalExposure(const Graphics::View& view);

        //! The entity whose camera component renders through the given view.
        [[nodiscard]] Framework::Entity* FindCameraEntity(const Graphics::View& view) const;

        [[nodiscard]] const GameFramework::WorldGraphicsSceneService* FindGraphics() const;
        [[nodiscard]] const Graphics::View* FindView(const GameFramework::WorldGraphicsSceneService* graphics) const;

        static bool DrawDebugModeSelector(const Graphics::View* view, Env::Name& mode);
        static bool DrawShadowSettings(Graphics::Shadows::Settings& settings);
        static bool DrawCullingSettings(Graphics::Culling::Settings& settings);
        static void DrawStatRow(const char* label, uint32_t value, uint32_t total);

        //! Atlas occupancy of the shadows of the rendered view. A level bias above zero means the requests overflowed the
        //! atlas, so every receiver reads coarser clip levels and local map mips.
        static void DrawShadowStats(const Graphics::View& view);

        static void DrawCullingStats(const Graphics::View& view);

        CommandHost* m_commands = nullptr;
        const Graphics::View* m_view = nullptr;
        InteractionID m_exposureInteraction;
        int32_t m_textureBudgetMiB = 0;
        bool m_isDemoWindowVisible = false;
    };
} // namespace FE::Commands
