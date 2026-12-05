#pragma once
#include <Framework/Entities/EntityWorld.h>
#include <GameSample/GameSample.h>
#include <Graphics/Features/PostProcess/Exposure.h>
#include <Graphics/Features/PostProcess/PostProcess.h>
#include <Graphics/Features/Shadows/Shadows.h>
#include <Graphics/Scene/Culling.h>
#include <Graphics/Scene/Scene.h>
#include <Graphics/Scene/View.h>

namespace FE::GameSample
{
    //! @brief Shows the debug modes offered by the world's camera views and applies the selected one to all of them.
    struct RenderingControls final
    {
        //! Invalid for lit output; otherwise a mode name published by a view module.
        Env::Name m_debugMode;
        //! Applied to every camera view; statistics are shown for the first one.
        Graphics::Culling::Settings m_cullingSettings;
        bool m_isDebugWindowDetached = false;
        bool m_isDemoWindowVisible = false;
        bool m_forceCoarseShadowPages = false;
        bool m_usesScreenSpaceShadow = true;
        int32_t m_textureBudgetMiB = 0;
        int32_t m_shadowRayCount = int32_t(Graphics::Shadows::Settings{}.m_rayCount);
        int32_t m_shadowRaySampleCount = int32_t(Graphics::Shadows::Settings{}.m_raySampleCount);
        float m_shadowUpscaleLevelBias = Graphics::Shadows::Settings{}.m_upscaleLevelBias;
        float m_shadowKernelRadius = Graphics::Shadows::Settings{}.m_maxKernelRadius;

        //! Apply the rendering options of the command line.
        void Configure(const Options& options);

        void Draw(Framework::EntityWorld& world, bool visible = true);

        //! Report the most recent statistics of the first camera view, e.g. at the end of a smoke run.
        static void LogCullingStats(Framework::EntityWorld& world);

        static void LogPostProcessStats(const Graphics::View& view);

        //! Casters tested and drawn by all clip levels; the page pyramids cull those that touch no drawn page, so static casters
        //! are only drawn into pages that were not cached.
        static void LogShadowStats(const Graphics::View& view);

    private:
        //! The entity whose camera component renders through the given view.
        static Framework::Entity* FindCameraEntity(const Framework::EntityWorld& world, const Graphics::View* view);

        static Graphics::Exposure::Settings* FindExposureSettings(const Graphics::PostProcessProfile& profile);

        //! Edits replace the camera's component, the one owner of the view's global volume; CameraSystem extracts them.
        static void DrawGlobalExposure(Framework::EntityWorld& world, const Graphics::View* view);

        static void DrawPostProcess(Framework::EntityWorld& world, const Graphics::Scene& scene);
        void PlaceDebugWindow() const;
        void DrawTextureStreaming();
        void DrawShadowSettings();
        void DrawDebugModeSelector(const Graphics::Scene& scene);
        void DrawCullingSettings();
        static void DrawStatRow(const char* label, uint32_t value, uint32_t total);

        //! Atlas occupancy of the shadows of the first camera view. A level bias above zero means the requests overflowed the
        //! atlas, so every receiver reads coarser clip levels and local map mips.
        static void DrawShadowStats(const Graphics::Scene& scene);

        static void DrawCullingStats(const Graphics::Scene& scene);
        void ApplyDebugMode(const Graphics::Scene& scene) const;
        void ApplyCullingSettings(const Graphics::Scene& scene) const;
        void ApplyShadowSettings(const Graphics::Scene& scene) const;
        static void DrawFrozenFrustum(const Graphics::Scene& scene);
    };
} // namespace FE::GameSample
