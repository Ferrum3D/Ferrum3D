#include <Core/CLI/CommandLine.h>
#include <Core/IO/BaseIO.h>
#include <Core/Jobs/Jobs.h>
#include <Framework/Entities/EntityCommandList.h>
#include <GameFramework/Application.h>
#include <GameFramework/Components/CameraComponent.h>
#include <GameFramework/Components/MeshComponent.h>
#include <GameFramework/Components/PostProcessComponent.h>
#include <GameFramework/Components/TransformComponents.h>
#include <GameFramework/Services/WorldGraphicsSceneService.h>
#include <GameSample/GameSample.h>
#include <Graphics/Assets/TextureStreamer.h>
#include <Graphics/Features/PostProcess/Exposure.h>
#include <Graphics/Features/PostProcess/PostProcessVolumesSceneModule.h>
#include <Graphics/Features/Shadows/Shadows.h>
#include <Graphics/Renderer.h>
#include <Graphics/Scene/Culling.h>
#include <Graphics/Scene/Scene.h>
#include <Graphics/Scene/View.h>
#include <charconv>
#include <imgui.h>

#if FE_DEVELOPMENT
#    include <Editor/Application.h>
#endif

using namespace FE;

static const IO::AssetID kWorldAssetId("AAA69126-4427-4055-B1C4-04013AAE10A0");

namespace
{
    constexpr const char* kLitModeLabel = "lit";
    constexpr const char* kLodModeLabel = "lod";

    constexpr ImU32 kFrozenFrustumColor = IM_COL32(255, 200, 40, 255);
    constexpr float kFrustumLineThickness = 2.0f;


    //! Projects the frozen culling frustum into the current camera, clipping its edges against the camera plane.
    struct FrustumOverlay final
    {
        Matrix4x4 m_viewProjection;
        ImVec2 m_origin;
        ImVec2 m_size;


        void Draw(ImDrawList& drawList, const Matrix4x4& frozenViewProjection) const
        {
            // Reverse-Z puts the near plane at depth one and the far plane at depth zero.
            const Matrix4x4 clipToWorld = Math::Invert(frozenViewProjection);
            Vector4 corners[8];
            for (uint32_t corner = 0; corner < 8; ++corner)
            {
                const Vector4 ndc((corner & 1) ? 1.0f : -1.0f, (corner & 2) ? 1.0f : -1.0f, (corner & 4) ? 1.0f : 0.0f, 1.0f);
                const Vector4 world = ndc * clipToWorld;
                corners[corner] = Vector4(world.x / world.w, world.y / world.w, world.z / world.w, 1.0f) * m_viewProjection;
            }

            constexpr uint32_t kEdges[12][2] = { { 0, 1 }, { 2, 3 }, { 4, 5 }, { 6, 7 }, { 0, 2 }, { 1, 3 },
                                                 { 4, 6 }, { 5, 7 }, { 0, 4 }, { 1, 5 }, { 2, 6 }, { 3, 7 } };
            for (const auto& edge : kEdges)
                DrawEdge(drawList, corners[edge[0]], corners[edge[1]]);
        }

    private:
        static constexpr float kMinClipW = 1e-3f;


        [[nodiscard]] ImVec2 ToScreen(const Vector4& clip) const
        {
            const float x = (clip.x / clip.w) * 0.5f + 0.5f;
            const float y = 0.5f - (clip.y / clip.w) * 0.5f;
            return ImVec2(m_origin.x + x * m_size.x, m_origin.y + y * m_size.y);
        }


        void DrawEdge(ImDrawList& drawList, Vector4 start, Vector4 end) const
        {
            if (start.w < kMinClipW && end.w < kMinClipW)
                return;

            // Move the endpoint behind the camera onto the plane in front of it.
            if (start.w < kMinClipW)
                start = start + (end - start) * ((kMinClipW - start.w) / (end.w - start.w));
            else if (end.w < kMinClipW)
                end = end + (start - end) * ((kMinClipW - end.w) / (start.w - end.w));

            drawList.AddLine(ToScreen(start), ToScreen(end), kFrozenFrustumColor, kFrustumLineThickness);
        }
    };


    //! Shows the debug modes offered by the world's camera views and applies the selected one to all of them.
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

        void Draw(Framework::EntityWorld& world, bool visible = true)
        {
            const auto* graphics = world.FindService<GameFramework::WorldGraphicsSceneService>();
            const Graphics::Scene* scene = graphics ? &graphics->GetScene() : nullptr;
            if (!visible)
            {
                if (scene)
                {
                    ApplyDebugMode(*scene);
                    ApplyCullingSettings(*scene);
                    ApplyShadowSettings(*scene);
                }

                return;
            }

            PlaceDebugWindow();
            if (ImGui::Begin("Rendering", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
            {
                ImGui::Text("%.1f FPS", ImGui::GetIO().Framerate);
                if (auto* textures = Graphics::Renderer::Get().GetTextureStreamer())
                {
                    ImGui::SliderInt("Texture streaming cap (MiB)",
                                     &m_textureBudgetMiB,
                                     0,
                                     16384,
                                     "%d",
                                     ImGuiSliderFlags_Logarithmic);
                    if (ImGui::IsItemDeactivatedAfterEdit())
                    {
                        const uint64_t budget = m_textureBudgetMiB == 0 ? std::numeric_limits<uint64_t>::max()
                                                                        : uint64_t(m_textureBudgetMiB) * 1024 * 1024;
                        textures->SetMemoryBudgetCap(budget);
                    }
                    ImGui::SetItemTooltip("Limits streamed textures. 0 uses the video memory budget of the OS.");
                    ImGui::Text("Budgeted textures %.1f MiB", double(textures->GetBudgetedBytes()) / (1024 * 1024));
                    ImGui::Text("Reserved texture heaps %.1f MiB", double(textures->GetMappedHeapBytes()) / (1024 * 1024));
                }
                if (scene != nullptr)
                {
                    DrawDebugModeSelector(*scene);
                    DrawCullingSettings();
                    ImGui::Checkbox("Force coarse shadow pages", &m_forceCoarseShadowPages);
                    ImGui::SetItemTooltip("Use only coarse shadow coverage for the directional light and local lights.\n"
                                          "Fine depth requests and transparent feedback are ignored.");
                    ImGui::Checkbox("Screen space directional shadow", &m_usesScreenSpaceShadow);
                    ImGui::SetItemTooltip("Shadow the directional light with the screen space shadow pass.\n"
                                          "Otherwise shading traces a short ray per pixel.");
                    ImGui::SliderInt("Shadow rays", &m_shadowRayCount, 1, 16);
                    ImGui::SetItemTooltip("Rays per pixel towards the directional light and each local light.");
                    ImGui::SliderInt("Shadow ray samples", &m_shadowRaySampleCount, 1, 16);
                    ImGui::SetItemTooltip("Shadow map samples along each ray.");
                    ImGui::SliderFloat("Shadow upscale bias", &m_shadowUpscaleLevelBias, -2.0f, 1.0f, "%.2f");
                    ImGui::SetItemTooltip("Shadow levels added beyond the output resolution when the view upscales.\n"
                                          "Negative is sharper; each level quadruples the shadow pages.");
                    ImGui::SliderFloat("Shadow kernel radius", &m_shadowKernelRadius, 0.0f, 2.0f, "%.3f m");
                    ImGui::SetItemTooltip("Largest distance around a receiver that its shadow rays cross, which bounds\n"
                                          "the width of penumbrae. Larger radii request more shadow pages.");
                    DrawShadowStats(*scene);
                    DrawCullingStats(*scene);
                    DrawPostProcess(world, *scene);
                }
                else
                {
                    ImGui::TextDisabled("The world has no graphics scene");
                }

                ImGui::Checkbox("ImGui demo", &m_isDemoWindowVisible);
            }

            ImGui::End();

            if (m_isDemoWindowVisible)
                ImGui::ShowDemoWindow(&m_isDemoWindowVisible);

            if (scene != nullptr)
            {
                ApplyDebugMode(*scene);
                ApplyCullingSettings(*scene);
                ApplyShadowSettings(*scene);
                DrawFrozenFrustum(*scene);
            }
        }


        //! Report the most recent statistics of the first camera view, e.g. at the end of a smoke run.
        static void LogCullingStats(Framework::EntityWorld& world)
        {
            const auto* graphics = world.FindService<GameFramework::WorldGraphicsSceneService>();
            if (graphics == nullptr || graphics->GetScene().GetViewCount() == 0)
                return;

            const Graphics::View& view = *graphics->GetScene().GetView(0);
            const auto* culling = view.GetModules().TryFind<Graphics::Culling::ViewModule>();
            if (culling == nullptr || !culling->GetStats().m_isValid)
            {
                Logger::LogWarning("No culling statistics were read back");
                return;
            }

            const Graphics::Culling::Stats& stats = culling->GetStats();
            Logger::LogInfo("Culling: {} instances tested, {} frustum culled, {} occlusion culled, {} rendered ({} late)",
                            stats.m_instanceCandidates,
                            stats.m_instanceFrustumCulled,
                            stats.m_instanceOcclusionCulled,
                            stats.m_instancesRendered,
                            stats.m_instancesRenderedLate);
            Logger::LogInfo("Culling: {} meshlets tested, {} frustum culled, {} occlusion culled, {} rendered, {} triangles",
                            stats.m_meshletCandidates,
                            stats.m_meshletFrustumCulled,
                            stats.m_meshletOcclusionCulled,
                            stats.m_meshletsRendered,
                            stats.m_trianglesRendered);
            for (uint32_t lodIndex = 0; lodIndex < Graphics::Culling::Stats::kMaxLodCount; ++lodIndex)
            {
                if (stats.m_lodInstances[lodIndex] != 0)
                    Logger::LogInfo("Culling: LOD {} rendered {} instances", lodIndex, stats.m_lodInstances[lodIndex]);
            }

            LogShadowStats(view);
            if (const auto* shadows = view.GetModules().TryFind<Graphics::Shadows::ViewModule>())
            {
                const Graphics::Shadows::PageStats pages = shadows->GetPageStats();
                Logger::LogInfo("Shadow atlas: mip bias {}, upscale bias {}, {} of {} pages used, {} drawn, {} overflowed",
                                pages.m_levelBias,
                                pages.m_upscaleLevelBias,
                                pages.m_usedPages,
                                Graphics::kShadowPhysicalPageCount,
                                pages.m_drawnPages,
                                pages.m_overflowPages);
            }

            LogPostProcessStats(view);
        }


        static void LogPostProcessStats(const Graphics::View& view)
        {
            const auto* stack = view.GetModules().TryFind<Graphics::PostProcessViewModule>();
            if (!stack)
                return;

            const auto* exposure = stack->TryFind<Graphics::Exposure::PostProcessModule>();
            if (exposure && exposure->HasReadback())
            {
                Logger::LogInfo("Post process: EV100 {}, metered EV100 {}, compensation {}, {} histogram samples",
                                exposure->GetEV100(),
                                exposure->GetReadback().m_meteredEV100,
                                exposure->GetSettings().m_compensation.m_value,
                                exposure->GetReadback().m_sampleCount);
            }

            if (const auto* volumes = view.GetScene()->GetModules().TryFind<Graphics::PostProcessVolumesSceneModule>())
            {
                Graphics::PostProcessVolumesSceneModule::Influences influences;
                volumes->Collect(view.GetCameraTransform().Translation(), influences);
                for (const auto& influence : influences)
                {
                    Logger::LogInfo("Post process box: priority {}, influence {}",
                                    influence.m_volume->m_priority,
                                    influence.m_weight);
                }
            }
        }


        //! Casters tested and drawn by all clip levels; the page pyramids cull those that touch no drawn page, so static casters
        //! are only drawn into pages that were not cached.
        static void LogShadowStats(const Graphics::View& view)
        {
            const auto* shadows = view.GetModules().TryFind<Graphics::Shadows::ViewModule>();
            if (shadows == nullptr)
                return;

            using Graphics::Shadows::Layer;
            for (const Layer layer : { Layer::kStatic, Layer::kDynamic })
            {
                const char* layerName = layer == Layer::kStatic ? "static" : "dynamic";
                const Graphics::Culling::Stats stats = shadows->GetCullingStats(layer);
                if (!stats.m_isValid)
                {
                    Logger::LogWarning("No {} directional shadow culling statistics were read back", layerName);
                    continue;
                }

                Logger::LogInfo("Directional shadow ({}): {} instances tested, {} frustum culled, {} page culled, {} rendered",
                                layerName,
                                stats.m_instanceCandidates,
                                stats.m_instanceFrustumCulled,
                                stats.m_instanceOcclusionCulled,
                                stats.m_instancesRendered);
                Logger::LogInfo("Directional shadow ({}): {} meshlets tested, {} page culled, {} rendered, {} triangles",
                                layerName,
                                stats.m_meshletCandidates,
                                stats.m_meshletOcclusionCulled,
                                stats.m_meshletsRendered,
                                stats.m_trianglesRendered);
            }
        }

    private:
        //! The entity whose camera component renders through the given view.
        static Framework::Entity* FindCameraEntity(const Framework::EntityWorld& world, const Graphics::View* view)
        {
            Framework::Entity* result = nullptr;
            world.TraverseRoots([&result, view](Framework::Entity& entity) {
                const auto* camera = entity.FindComponent<const GameFramework::CameraComponent>();
                if (!entity.IsActive() || !camera || camera->m_view.Get() != view)
                    return true;

                result = &entity;
                return false;
            });

            return result;
        }


        static Graphics::Exposure::Settings* FindExposureSettings(const Graphics::PostProcessProfile& profile)
        {
            for (const Rc<Graphics::PostProcessSettings>& settings : profile.m_modules)
            {
                if (auto* exposure = settings ? Rtti::Cast<Graphics::Exposure::Settings*>(settings.Get()) : nullptr)
                    return exposure;
            }

            return nullptr;
        }


        //! Edits replace the camera's component, the one owner of the view's global volume; CameraSystem extracts them.
        static void DrawGlobalExposure(Framework::EntityWorld& world, const Graphics::View* view)
        {
            const Framework::Entity* camera = FindCameraEntity(world, view);
            const auto* component = camera ? camera->FindComponent<const GameFramework::PostProcessComponent>() : nullptr;
            const Graphics::Exposure::Settings* current = component ? FindExposureSettings(component->m_profile) : nullptr;
            if (!current)
                return;

            bool isAutomatic = current->m_automatic.m_value;
            float manualEV100 = current->m_manualEV100.m_value;
            const bool automaticChanged = ImGui::Checkbox("Automatic exposure (global)", &isAutomatic);
            const bool manualChanged = ImGui::SliderFloat("Manual EV100 (global)", &manualEV100, 0, 20);
            if (!automaticChanged && !manualChanged)
                return;

            GameFramework::PostProcessComponent edited = *component;
            Graphics::Exposure::Settings* exposure = FindExposureSettings(edited.m_profile);
            if (automaticChanged)
                exposure->m_automatic = { true, isAutomatic };

            if (manualChanged)
                exposure->m_manualEV100 = { true, manualEV100 };

            Framework::EntityCommandList commands(world);
            commands.ReplaceComponent(camera->GetID(), std::move(edited));
            world.Submit(std::move(commands));
        }


        static void DrawPostProcess(Framework::EntityWorld& world, const Graphics::Scene& scene)
        {
            if (scene.GetViewCount() == 0 || !ImGui::CollapsingHeader("Post processing"))
                return;

            const auto* stack = scene.GetView(0)->GetModules().TryFind<Graphics::PostProcessViewModule>();
            if (!stack)
                return;

            DrawGlobalExposure(world, scene.GetView(0));

            if (const auto* exposure = stack->TryFind<Graphics::Exposure::PostProcessModule>())
            {
                ImGui::Text("Applied EV100: %.2f", exposure->GetEV100());
                if (exposure->HasReadback())
                {
                    const auto& readback = exposure->GetReadback();
                    ImGui::Text("Metered EV100: %.2f (%u samples)", readback.m_meteredEV100, readback.m_sampleCount);
                    float bins[Graphics::Exposure::kHistogramBinCount];
                    for (uint32_t index = 0; index < Graphics::Exposure::kHistogramBinCount; ++index)
                        bins[index] = static_cast<float>(readback.m_histogram[index]);

                    ImGui::PlotHistogram("Luminance histogram",
                                         bins,
                                         Graphics::Exposure::kHistogramBinCount,
                                         0,
                                         nullptr,
                                         0,
                                         FLT_MAX,
                                         ImVec2(260, 60));
                }
            }

            if (const auto* volumes = scene.GetModules().TryFind<Graphics::PostProcessVolumesSceneModule>())
            {
                Graphics::PostProcessVolumesSceneModule::Influences influences;
                volumes->Collect(scene.GetView(0)->GetCameraTransform().Translation(), influences);
                for (const auto& influence : influences)
                    ImGui::Text("Box priority %.0f: %.0f%%", influence.m_volume->m_priority, influence.m_weight * 100);
            }

            ImGui::TextWrapped("Move forward from the starting camera: priority 10 desaturates and darkens; "
                               "the overlapping priority 20 box restores color and brightens. Both fade at their boundaries.");
        }


        void PlaceDebugWindow() const
        {
            const ImGuiViewport* mainViewport = ImGui::GetMainViewport();
            if (!m_isDebugWindowDetached)
            {
                const ImVec2 position(mainViewport->WorkPos.x + 16.0f, mainViewport->WorkPos.y + 16.0f);
                ImGui::SetNextWindowPos(position, ImGuiCond_FirstUseEver);
                return;
            }

            // Outside the main viewport, ImGui moves the window into a platform window of its own.
            const ImVec2 position(mainViewport->Pos.x + mainViewport->Size.x + 32.0f, mainViewport->Pos.y);
            ImGui::SetNextWindowPos(position, ImGuiCond_Always);
        }


        void DrawDebugModeSelector(const Graphics::Scene& scene)
        {
            ImGui::Text("Camera views: %u", scene.GetViewCount());

            // Names are interned after the environment is initialized.
            const Env::Name lodMode(kLodModeLabel);
            bool isLodColored = m_debugMode == lodMode;
            if (ImGui::Checkbox("Color meshes by LOD", &isLodColored))
                m_debugMode = isLodColored ? lodMode : Env::Name{};

            const char* preview = m_debugMode.IsValid() ? m_debugMode.c_str() : kLitModeLabel;
            if (!ImGui::BeginCombo("Debug mode", preview))
                return;

            if (ImGui::Selectable(kLitModeLabel, !m_debugMode.IsValid()))
                m_debugMode = {};

            // Modes are grouped by the module that implements them; views of one scene share their module set.
            if (scene.GetViewCount() > 0)
            {
                scene.GetView(0)->GetModules().ForEachActive([this](const Graphics::ViewModuleBase& module) {
                    const festd::span<const Env::Name> modes = module.GetDebugModes();
                    if (modes.empty())
                        return;

                    ImGui::Separator();
                    for (const Env::Name mode : modes)
                    {
                        if (ImGui::Selectable(mode.c_str(), m_debugMode == mode))
                            m_debugMode = mode;
                    }
                });
            }

            ImGui::EndCombo();
        }


        void DrawCullingSettings()
        {
            if (!ImGui::CollapsingHeader("Culling", ImGuiTreeNodeFlags_DefaultOpen))
                return;

            Graphics::Culling::Settings& settings = m_cullingSettings;
            ImGui::Checkbox("Instance frustum culling", &settings.m_instanceFrustumCulling);
            ImGui::Checkbox("Instance occlusion culling", &settings.m_instanceOcclusionCulling);
            ImGui::Checkbox("Meshlet frustum culling", &settings.m_meshletFrustumCulling);
            ImGui::Checkbox("Meshlet occlusion culling", &settings.m_meshletOcclusionCulling);
            ImGui::Checkbox("LOD selection", &settings.m_lodSelection);

            ImGui::BeginDisabled(!settings.m_lodSelection);
            ImGui::SliderFloat("LOD error (px)",
                               &settings.m_lodErrorThreshold,
                               0.25f,
                               32.0f,
                               "%.2f",
                               ImGuiSliderFlags_Logarithmic);
            ImGui::EndDisabled();

            ImGui::Checkbox("Freeze culling camera", &settings.m_freezeCulling);
            ImGui::SetItemTooltip("All culling keeps the camera of the frame the freeze started.\n"
                                  "Occlusion culling tests against the depth pyramid captured in that frame.");
        }


        static void DrawStatRow(const char* label, const uint32_t value, const uint32_t total)
        {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(label);
            ImGui::TableNextColumn();
            ImGui::Text("%u", value);
            ImGui::TableNextColumn();
            if (total != 0)
                ImGui::Text("%.1f%%", 100.0f * static_cast<float>(value) / static_cast<float>(total));
        }


        //! Atlas occupancy of the shadows of the first camera view. A level bias above zero means the requests overflowed the
        //! atlas, so every receiver reads coarser clip levels and local map mips.
        static void DrawShadowStats(const Graphics::Scene& scene)
        {
            if (!ImGui::CollapsingHeader("Shadow atlas", ImGuiTreeNodeFlags_DefaultOpen))
                return;

            const auto* shadows =
                scene.GetViewCount() > 0 ? scene.GetView(0)->GetModules().TryFind<Graphics::Shadows::ViewModule>() : nullptr;
            const Graphics::Shadows::PageStats stats =
                shadows != nullptr ? shadows->GetPageStats() : Graphics::Shadows::PageStats{};
            if (!stats.m_isValid)
            {
                ImGui::TextDisabled("No statistics yet");
                return;
            }

            ImGui::Text("Shadow mip bias: %u (upscale %.2f)", stats.m_levelBias, stats.m_upscaleLevelBias);
            ImGui::SetItemTooltip("Clip levels and local map mips skipped by every receiver.\n"
                                  "It rises while page requests overflow the atlas.\n"
                                  "Upscaling views select finer levels, following the output pixels.");
            if (ImGui::BeginTable("ShadowStats", 3, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_RowBg))
            {
                DrawStatRow("Atlas pages used", stats.m_usedPages, Graphics::kShadowPhysicalPageCount);
                DrawStatRow("Pages drawn", stats.m_drawnPages, 0);
                DrawStatRow("Requests overflowed", stats.m_overflowPages, 0);
                ImGui::EndTable();
            }
        }


        static void DrawCullingStats(const Graphics::Scene& scene)
        {
            if (!ImGui::CollapsingHeader("Culling statistics", ImGuiTreeNodeFlags_DefaultOpen))
                return;

            const auto* culling =
                scene.GetViewCount() > 0 ? scene.GetView(0)->GetModules().TryFind<Graphics::Culling::ViewModule>() : nullptr;
            if (culling == nullptr || !culling->GetStats().m_isValid)
            {
                ImGui::TextDisabled("No statistics yet");
                return;
            }

            const Graphics::Culling::Stats& stats = culling->GetStats();
            if (ImGui::BeginTable("CullingStats", 3, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_RowBg))
            {
                DrawStatRow("Instances tested", stats.m_instanceCandidates, stats.m_instanceCandidates);
                DrawStatRow("  frustum culled", stats.m_instanceFrustumCulled, stats.m_instanceCandidates);
                DrawStatRow("  occlusion culled", stats.m_instanceOcclusionCulled, stats.m_instanceCandidates);
                DrawStatRow("  rendered", stats.m_instancesRendered, stats.m_instanceCandidates);
                DrawStatRow("    in late phase", stats.m_instancesRenderedLate, stats.m_instancesRendered);
                DrawStatRow("Meshlets tested", stats.m_meshletCandidates, stats.m_meshletCandidates);
                DrawStatRow("  frustum culled", stats.m_meshletFrustumCulled, stats.m_meshletCandidates);
                DrawStatRow("  occlusion culled", stats.m_meshletOcclusionCulled, stats.m_meshletCandidates);
                DrawStatRow("  rendered", stats.m_meshletsRendered, stats.m_meshletCandidates);
                DrawStatRow("Triangles rendered", stats.m_trianglesRendered, 0);
                ImGui::EndTable();
            }

            ImGui::TextUnformatted("Rendered instances per LOD");
            for (uint32_t lodIndex = 0; lodIndex < Graphics::Culling::Stats::kMaxLodCount; ++lodIndex)
            {
                if (stats.m_lodInstances[lodIndex] != 0)
                    ImGui::BulletText("LOD %u: %u", lodIndex, stats.m_lodInstances[lodIndex]);
            }
        }


        void ApplyDebugMode(const Graphics::Scene& scene) const
        {
            for (uint32_t viewIndex = 0; viewIndex < scene.GetViewCount(); ++viewIndex)
                scene.GetView(viewIndex)->SetDebugMode(m_debugMode);
        }


        void ApplyCullingSettings(const Graphics::Scene& scene) const
        {
            for (uint32_t viewIndex = 0; viewIndex < scene.GetViewCount(); ++viewIndex)
            {
                auto* culling = scene.GetView(viewIndex)->GetModules().TryFind<Graphics::Culling::ViewModule>();
                if (culling != nullptr)
                    culling->m_settings = m_cullingSettings;
            }
        }


        void ApplyShadowSettings(const Graphics::Scene& scene) const
        {
            for (uint32_t viewIndex = 0; viewIndex < scene.GetViewCount(); ++viewIndex)
            {
                auto* shadows = scene.GetView(viewIndex)->GetModules().TryFind<Graphics::Shadows::ViewModule>();
                if (shadows != nullptr)
                {
                    shadows->m_settings.m_forceCoarsePages = m_forceCoarseShadowPages;
                    shadows->m_settings.m_usesScreenSpaceShadow = m_usesScreenSpaceShadow;
                    shadows->m_settings.m_rayCount = uint32_t(m_shadowRayCount);
                    shadows->m_settings.m_raySampleCount = uint32_t(m_shadowRaySampleCount);
                    shadows->m_settings.m_upscaleLevelBias = m_shadowUpscaleLevelBias;
                    shadows->m_settings.m_maxKernelRadius = m_shadowKernelRadius;
                }
            }
        }


        static void DrawFrozenFrustum(const Graphics::Scene& scene)
        {
            if (scene.GetViewCount() == 0)
                return;

            const Graphics::View& view = *scene.GetView(0);
            const auto* culling = view.GetModules().TryFind<Graphics::Culling::ViewModule>();
            if (culling == nullptr || !culling->IsFrozen())
                return;

            ImGuiViewport* mainViewport = ImGui::GetMainViewport();
            const FrustumOverlay overlay{ view.GetViewProjectionMatrix(), mainViewport->Pos, mainViewport->Size };
            overlay.Draw(*ImGui::GetBackgroundDrawList(mainViewport), culling->GetFrozenViewProjection());
        }
    };


    //! Parses comma-separated floats, e.g. "1.5,2,-3".
    template<uint32_t TCount>
    bool ParseFloats(const festd::string_view text, float (&values)[TCount])
    {
        const char* current = text.data();
        const char* end = text.data() + text.size();
        for (uint32_t valueIndex = 0; valueIndex < TCount; ++valueIndex)
        {
            const auto [next, error] = std::from_chars(current, end, values[valueIndex]);
            if (error != std::errc{})
                return false;

            current = next;
            const bool isLast = valueIndex + 1 == TCount;
            if (isLast)
                return current == end;

            if (current == end || *current != ',')
                return false;

            ++current;
        }

        return true;
    }


    //! Places the camera of benchmark runs: --camera x,y,z,pitch,yaw with angles in degrees.
    struct CameraOverride final
    {
        Transform m_transform = Transform::Identity();
        bool m_isPending = false;

        void Parse()
        {
            const auto value = Cli::GetValue("--camera");
            if (!value)
                return;

            float values[5];
            if (!ParseFloats(*value, values))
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


#if FE_DEVELOPMENT
    struct GameSampleEditorApplication final : public Editor::Application
    {
        RenderingControls m_controls;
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
            if (!Cli::Check("--smoke") || m_smokePickRequested)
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
#endif
} // namespace


int FE::GameSample::Run(const int argc, const char** argv, const bool editor)
{
    Env::ApplicationInfo info;
    info.m_name = editor ? "Ferrum3D - Game Sample Editor" : "Ferrum3D - Game Sample";
    info.m_domains = editor ? Env::DomainFlags::kRuntime | Env::DomainFlags::kEditor : Env::DomainFlags::kRuntime;
    Env::Init(info, argc, argv);

    // Editor fonts and ImGui settings use paths relative to the sample build directory.
    IO::Directory::SetCurrentDirectory(FE_GAME_RUNTIME_DIRECTORY);

    GameFramework::Application* application = nullptr;
    RenderingControls* controls = nullptr;
    if (editor)
    {
#if FE_DEVELOPMENT
        auto* instance = Memory::DefaultNew<GameSampleEditorApplication>();
        application = instance;
        controls = &instance->m_controls;
#else
        Logger::LogError("The editor is not available in shipping builds");
        Env::Shutdown();
        return 1;
#endif
    }
    else
    {
        auto* instance = Memory::DefaultNew<GameSampleApplication>();
        instance->m_cameraOverride.Parse();
        application = instance;
        controls = &instance->m_controls;
    }

    controls->m_isDebugWindowDetached = Cli::Check("--detach-debug-window");
    controls->m_cullingSettings.m_instanceOcclusionCulling = !Cli::Check("--no-occlusion-culling");
    controls->m_cullingSettings.m_meshletOcclusionCulling = !Cli::Check("--no-occlusion-culling");
    controls->m_cullingSettings.m_lodSelection = !Cli::Check("--no-lod-selection");

    // --shadow-rays rays,samples sets the shadow rays per pixel and the samples along each, e.g. to compare their cost.
    if (const auto shadowRays = Cli::GetValue("--shadow-rays"))
    {
        float values[2];
        if (ParseFloats(*shadowRays, values) && values[0] >= 1.0f && values[1] >= 1.0f)
        {
            controls->m_shadowRayCount = int32_t(values[0]);
            controls->m_shadowRaySampleCount = int32_t(values[1]);
        }
        else
        {
            Logger::LogWarning("--shadow-rays expects rays,samples of at least one");
        }
    }

    // --shadow-upscale-bias b sets the shadow levels added beyond the output resolution when the view upscales.
    if (const auto upscaleBias = Cli::GetValue("--shadow-upscale-bias"))
    {
        float values[1];
        if (ParseFloats(*upscaleBias, values))
            controls->m_shadowUpscaleLevelBias = values[0];
        else
            Logger::LogWarning("--shadow-upscale-bias expects a number of levels");
    }

    // --shadow-kernel r sets the largest distance in meters around a receiver that its shadow rays cross.
    if (const auto kernelRadius = Cli::GetValue("--shadow-kernel"))
    {
        float values[1];
        if (ParseFloats(*kernelRadius, values) && values[0] >= 0.0f)
            controls->m_shadowKernelRadius = values[0];
        else
            Logger::LogWarning("--shadow-kernel expects a radius in meters");
    }

    // "deferred" names the lit pipeline in command lines predating per-module debug modes.
    if (const auto debugMode = Cli::GetValue("--visibility-debug"); debugMode && *debugMode != "deferred")
        controls->m_debugMode = Env::Name(*debugMode);

    GameFramework::ApplicationSettings settings;
    settings.m_assetDirectory = FE_GAME_ASSET_DIRECTORY;
    settings.m_world = kWorldAssetId;

    // Benchmark runs: --window 1920x1080 sets the window size, --frames N exits after N frames, --paused keeps the world
    // still so that falling bodies do not change the view.
    settings.m_startPaused = Cli::Check("--paused");
    if (const auto window = Cli::GetValue("--window"))
    {
        const char* end = window->data() + window->size();
        int32_t width = 0;
        int32_t height = 0;
        const auto widthResult = std::from_chars(window->data(), end, width);
        const bool hasSeparator = widthResult.ec == std::errc{} && widthResult.ptr != end && *widthResult.ptr == 'x';
        if (hasSeparator && std::from_chars(widthResult.ptr + 1, end, height).ec == std::errc{})
            settings.m_windowSize = Vector2Int(width, height);
    }

    uint32_t frameLimit = 0;
    if (const auto frames = Cli::GetValue("--frames"))
        std::from_chars(frames->data(), frames->data() + frames->size(), frameLimit);

    int32_t exitCode = 0;
    const bool smoke = Cli::Check("--smoke");
    Jobs::DispatchMainThread([&] {
        const bool initialized = application->Initialize(settings);
        auto* textureStreamer = initialized ? Graphics::Renderer::Get().GetTextureStreamer() : nullptr;
        if (initialized)
        {
            // Smoke runs default to a few frames; --frames lets them settle, e.g. for the shadow statistics.
            exitCode = application->Run(smoke && frameLimit == 0 ? 8 : frameLimit);
            if (smoke && exitCode == 0)
            {
                const auto diagnostics = application->GetWorld().GetScheduleDiagnostics();
                Logger::LogInfo(
                    "GameSample rendered its disk world successfully: {} scheduler jobs, {} cascade batches, {} callbacks",
                    diagnostics.m_jobs,
                    diagnostics.m_treeBatches,
                    diagnostics.m_callbacks);
                RenderingControls::LogCullingStats(application->GetWorld());
                if (textureStreamer)
                {
                    const Graphics::TextureStreamer::Statistics statistics = textureStreamer->GetStatistics();
                    Logger::LogInfo("Texture streaming: {} budgeted bytes, {} reserved heap bytes, {} reserved textures, {} "
                                    "tiles mapped, {} tiles unmapped",
                                    textureStreamer->GetBudgetedBytes(),
                                    textureStreamer->GetMappedHeapBytes(),
                                    statistics.m_reservedTextureCount,
                                    statistics.m_mappedTileCount,
                                    statistics.m_unmappedTileCount);
                }
            }
        }
        else
        {
            exitCode = 1;
        }

        application->Shutdown();
        Jobs::StopJobSystem();
    });

    Jobs::StartJobSystem();
    Memory::DefaultDelete(application);
    Env::Shutdown();
    return exitCode;
}
