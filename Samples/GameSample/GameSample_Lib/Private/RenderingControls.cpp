#include <Framework/Entities/EntityCommandList.h>
#include <Framework/UI/Controls.h>
#include <GameFramework/Components/CameraComponent.h>
#include <GameFramework/Components/PostProcessComponent.h>
#include <GameFramework/Services/WorldGraphicsSceneService.h>
#include <GameSample/Parsing.h>
#include <GameSample/RenderingControls.h>
#include <Graphics/Assets/TextureStreamer.h>
#include <Graphics/Features/PostProcess/PostProcessVolumesSceneModule.h>
#include <Graphics/Renderer.h>
#include <imgui.h>

namespace FE::GameSample
{
    namespace
    {
        constexpr const char* kLitModeLabel = "lit";
        constexpr const char* kLodModeLabel = "lod";

        constexpr ImU32 kFrozenFrustumColor = IM_COL32(255, 200, 40, 255);
        constexpr float kFrustumLineThickness = 2.0f;
        constexpr float kWindowWidth = 440.0f;


        bool CheckboxRow(const char* label, bool* value, const char* tooltip = nullptr)
        {
            UI::PropertyRow(label, { .m_tooltip = tooltip });
            return UI::Checkbox(Fmt::FixedFormat("##{}", label).c_str(), value);
        }


        bool SliderIntRow(const char* label, int32_t* value, const int32_t min, const int32_t max, const char* tooltip)
        {
            UI::PropertyRow(label, { .m_tooltip = tooltip });
            return UI::SliderInt(Fmt::FixedFormat("##{}", label).c_str(), value, min, max);
        }


        bool SliderFloatRow(const char* label, float* value, const float min, const float max, const char* format,
                            const char* units, const char* tooltip, const ImGuiSliderFlags flags = ImGuiSliderFlags_None)
        {
            UI::PropertyRow(label, { .m_tooltip = tooltip });
            return UI::SliderFloat(Fmt::FixedFormat("##{}", label).c_str(), value, min, max, format, units, flags);
        }


        void TextRow(const char* label, const char* text)
        {
            UI::PropertyRow(label);
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(text);
        }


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
    } // namespace


    void RenderingControls::Configure(const Options& options)
    {
        m_isDebugWindowDetached = static_cast<bool>(options.m_detachDebugWindow);
        m_cullingSettings.m_instanceOcclusionCulling = !options.m_noOcclusionCulling;
        m_cullingSettings.m_meshletOcclusionCulling = !options.m_noOcclusionCulling;
        m_cullingSettings.m_lodSelection = !options.m_noLodSelection;

        // --shadow-rays rays,samples sets the shadow rays per pixel and the samples along each, e.g. to compare their cost.
        if (options.m_shadowRays)
        {
            float values[2];
            if (ParseFloats(options.m_shadowRays.Get(), values) && values[0] >= 1.0f && values[1] >= 1.0f)
            {
                m_shadowRayCount = int32_t(values[0]);
                m_shadowRaySampleCount = int32_t(values[1]);
            }
            else
            {
                Logger::LogWarning("--shadow-rays expects rays,samples of at least one");
            }
        }

        // --shadow-upscale-bias b sets the shadow levels added beyond the output resolution when the view upscales.
        if (options.m_shadowUpscaleBias)
        {
            float values[1];
            if (ParseFloats(options.m_shadowUpscaleBias.Get(), values))
                m_shadowUpscaleLevelBias = values[0];
            else
                Logger::LogWarning("--shadow-upscale-bias expects a number of levels");
        }

        // --shadow-kernel r sets the largest distance in meters around a receiver that its shadow rays cross.
        if (options.m_shadowKernel)
        {
            float values[1];
            if (ParseFloats(options.m_shadowKernel.Get(), values) && values[0] >= 0.0f)
                m_shadowKernelRadius = values[0];
            else
                Logger::LogWarning("--shadow-kernel expects a radius in meters");
        }

        // "deferred" names the lit pipeline in command lines predating per-module debug modes.
        if (options.m_visibilityDebug && options.m_visibilityDebug.Get() != "deferred")
            m_debugMode = Env::Name(options.m_visibilityDebug.Get());
    }


    void RenderingControls::Draw(Framework::EntityWorld& world, bool visible)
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
        const float width = UI::Scaled(kWindowWidth);
        ImGui::SetNextWindowSizeConstraints(ImVec2(width, 0.0f), ImVec2(width, FLT_MAX));
        if (ImGui::Begin("Rendering", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
        {
            char framerate[32];
            snprintf(framerate, sizeof(framerate), "%.1f FPS", ImGui::GetIO().Framerate);
            UI::Badge(framerate, UI::Tone::kInfo);
            if (UI::BeginPropertyGrid("General"))
            {
                DrawTextureStreaming();
                if (scene != nullptr)
                {
                    DrawDebugModeSelector(*scene);
                    DrawShadowSettings();
                }

                CheckboxRow("ImGui demo", &m_isDemoWindowVisible);
                UI::EndPropertyGrid();
            }

            if (scene != nullptr)
            {
                DrawCullingSettings();
                DrawShadowStats(*scene);
                DrawCullingStats(*scene);
                DrawPostProcess(world, *scene);
            }
            else
            {
                UI::Notice(UI::Tone::kInfo, "The world has no graphics scene");
            }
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


    void RenderingControls::DrawTextureStreaming()
    {
        auto* textures = Graphics::Renderer::Get().GetTextureStreamer();
        if (textures == nullptr)
            return;

        constexpr int32_t kMinBudget = 0;
        constexpr int32_t kMaxBudget = 16384;
        UI::NumberDesc desc;
        desc.m_min = &kMinBudget;
        desc.m_max = &kMaxBudget;
        desc.m_format = "%d";
        desc.m_units = "MiB";
        desc.m_flags = ImGuiSliderFlags_Logarithmic;
        UI::PropertyRow("Texture streaming cap",
                        { .m_tooltip = "Limits streamed textures. 0 uses the video memory budget of the OS." });
        UI::SliderNumber("##TextureBudget", ImGuiDataType_S32, &m_textureBudgetMiB, desc);
        if (ImGui::IsItemDeactivatedAfterEdit())
        {
            const uint64_t budget =
                m_textureBudgetMiB == 0 ? std::numeric_limits<uint64_t>::max() : uint64_t(m_textureBudgetMiB) * 1024 * 1024;
            textures->SetMemoryBudgetCap(budget);
        }

        constexpr double kMiB = 1024.0 * 1024.0;
        char text[32];
        snprintf(text, sizeof(text), "%.1f MiB", double(textures->GetBudgetedBytes()) / kMiB);
        TextRow("Budgeted textures", text);
        snprintf(text, sizeof(text), "%.1f MiB", double(textures->GetMappedHeapBytes()) / kMiB);
        TextRow("Reserved texture heaps", text);
    }


    void RenderingControls::DrawShadowSettings()
    {
        CheckboxRow("Force coarse shadow pages",
                    &m_forceCoarseShadowPages,
                    "Use only coarse shadow coverage for the directional light and local lights.\n"
                    "Fine depth requests and transparent feedback are ignored.");
        CheckboxRow("Screen space directional shadow",
                    &m_usesScreenSpaceShadow,
                    "Shadow the directional light with the screen space shadow pass.\n"
                    "Otherwise shading traces a short ray per pixel.");
        SliderIntRow("Shadow rays",
                     &m_shadowRayCount,
                     1,
                     16,
                     "Rays per pixel towards the directional light and each local light.");
        SliderIntRow("Shadow ray samples", &m_shadowRaySampleCount, 1, 16, "Shadow map samples along each ray.");
        SliderFloatRow("Shadow upscale bias",
                       &m_shadowUpscaleLevelBias,
                       -2.0f,
                       1.0f,
                       "%.2f",
                       nullptr,
                       "Shadow levels added beyond the output resolution when the view upscales.\n"
                       "Negative is sharper; each level quadruples the shadow pages.");
        SliderFloatRow("Shadow kernel radius",
                       &m_shadowKernelRadius,
                       0.0f,
                       2.0f,
                       "%.3f",
                       "m",
                       "Largest distance around a receiver that its shadow rays cross, which bounds\n"
                       "the width of penumbrae. Larger radii request more shadow pages.");
    }


    void RenderingControls::LogCullingStats(Framework::EntityWorld& world)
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


    void RenderingControls::LogPostProcessStats(const Graphics::View& view)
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


    void RenderingControls::LogShadowStats(const Graphics::View& view)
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


    Framework::Entity* RenderingControls::FindCameraEntity(const Framework::EntityWorld& world, const Graphics::View* view)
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


    Graphics::Exposure::Settings* RenderingControls::FindExposureSettings(const Graphics::PostProcessProfile& profile)
    {
        for (const Rc<Graphics::PostProcessSettings>& settings : profile.m_modules)
        {
            if (auto* exposure = settings ? Rtti::Cast<Graphics::Exposure::Settings*>(settings.Get()) : nullptr)
                return exposure;
        }

        return nullptr;
    }


    void RenderingControls::DrawGlobalExposure(Framework::EntityWorld& world, const Graphics::View* view)
    {
        const Framework::Entity* camera = FindCameraEntity(world, view);
        const auto* component = camera ? camera->FindComponent<const GameFramework::PostProcessComponent>() : nullptr;
        const Graphics::Exposure::Settings* current = component ? FindExposureSettings(component->m_profile) : nullptr;
        if (!current)
            return;

        bool isAutomatic = current->m_automatic.m_value;
        float manualEV100 = current->m_manualEV100.m_value;
        bool automaticChanged = false;
        bool manualChanged = false;
        if (UI::BeginPropertyGrid("GlobalExposure"))
        {
            automaticChanged = CheckboxRow("Automatic exposure (global)", &isAutomatic);
            manualChanged = SliderFloatRow("Manual EV100 (global)", &manualEV100, 0.0f, 20.0f, "%.2f", "EV", nullptr);
            UI::EndPropertyGrid();
        }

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


    void RenderingControls::DrawPostProcess(Framework::EntityWorld& world, const Graphics::Scene& scene)
    {
        if (scene.GetViewCount() == 0)
            return;

        if (!UI::BeginSection("Post processing", FE_ICON_MD_TUNE, UI::Colors::kTextSecondary, false))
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

                ImGui::PlotHistogram("##LuminanceHistogram",
                                     bins,
                                     Graphics::Exposure::kHistogramBinCount,
                                     0,
                                     nullptr,
                                     0,
                                     FLT_MAX,
                                     ImVec2(-FLT_MIN, UI::Scaled(60.0f)));
                ImGui::SetItemTooltip("Luminance histogram");
            }
        }

        if (const auto* volumes = scene.GetModules().TryFind<Graphics::PostProcessVolumesSceneModule>())
        {
            Graphics::PostProcessVolumesSceneModule::Influences influences;
            volumes->Collect(scene.GetView(0)->GetCameraTransform().Translation(), influences);
            for (const auto& influence : influences)
                ImGui::Text("Box priority %.0f: %.0f%%", influence.m_volume->m_priority, influence.m_weight * 100);
        }

        ImGui::PushStyleColor(ImGuiCol_Text, UI::Colors::kTextSecondary);
        ImGui::TextWrapped("Move forward from the starting camera: priority 10 desaturates and darkens; "
                           "the overlapping priority 20 box restores color and brightens. Both fade at their boundaries.");
        ImGui::PopStyleColor();
    }


    void RenderingControls::PlaceDebugWindow() const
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


    void RenderingControls::DrawDebugModeSelector(const Graphics::Scene& scene)
    {
        TextRow("Camera views", Fmt::FixedFormat("{}", scene.GetViewCount()).c_str());

        // Names are interned after the environment is initialized.
        const Env::Name lodMode(kLodModeLabel);
        bool isLodColored = m_debugMode == lodMode;
        if (CheckboxRow("Color meshes by LOD", &isLodColored))
            m_debugMode = isLodColored ? lodMode : Env::Name{};

        const char* preview = m_debugMode.IsValid() ? m_debugMode.c_str() : kLitModeLabel;
        UI::PropertyRow("Debug mode");
        if (!UI::BeginCombo("##DebugMode", preview))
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


    void RenderingControls::DrawCullingSettings()
    {
        if (!UI::BeginSection("Culling", FE_ICON_MD_CAMERA, UI::GetTintColor(Editor::IconTint::kCamera)))
            return;

        if (!UI::BeginPropertyGrid("CullingSettings"))
            return;

        Graphics::Culling::Settings& settings = m_cullingSettings;
        CheckboxRow("Instance frustum culling", &settings.m_instanceFrustumCulling);
        CheckboxRow("Instance occlusion culling", &settings.m_instanceOcclusionCulling);
        CheckboxRow("Meshlet frustum culling", &settings.m_meshletFrustumCulling);
        CheckboxRow("Meshlet occlusion culling", &settings.m_meshletOcclusionCulling);
        CheckboxRow("LOD selection", &settings.m_lodSelection);

        ImGui::BeginDisabled(!settings.m_lodSelection);
        SliderFloatRow("LOD error",
                       &settings.m_lodErrorThreshold,
                       0.25f,
                       32.0f,
                       "%.2f",
                       "px",
                       nullptr,
                       ImGuiSliderFlags_Logarithmic);
        ImGui::EndDisabled();

        CheckboxRow("Freeze culling camera",
                    &settings.m_freezeCulling,
                    "All culling keeps the camera of the frame the freeze started.\n"
                    "Occlusion culling tests against the depth pyramid captured in that frame.");
        UI::EndPropertyGrid();
    }


    void RenderingControls::DrawStatRow(const char* label, const uint32_t value, const uint32_t total)
    {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::PushStyleColor(ImGuiCol_Text, UI::Colors::kTextSecondary);
        ImGui::TextUnformatted(label);
        ImGui::PopStyleColor();
        ImGui::TableNextColumn();
        {
            const UI::FontScope font(UI::Font::kMono, UI::FontSize::kMono);
            ImGui::Text("%u", value);
            ImGui::TableNextColumn();
            if (total != 0)
            {
                ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(UI::Colors::kTextMuted),
                                   "%.1f%%",
                                   100.0f * static_cast<float>(value) / static_cast<float>(total));
            }
        }
    }


    void RenderingControls::DrawShadowStats(const Graphics::Scene& scene)
    {
        if (!UI::BeginSection("Shadow atlas", FE_ICON_COD_LAYERS))
            return;

        const auto* shadows =
            scene.GetViewCount() > 0 ? scene.GetView(0)->GetModules().TryFind<Graphics::Shadows::ViewModule>() : nullptr;
        const Graphics::Shadows::PageStats stats = shadows != nullptr ? shadows->GetPageStats() : Graphics::Shadows::PageStats{};
        if (!stats.m_isValid)
        {
            UI::Notice(UI::Tone::kNeutral, "No statistics yet");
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


    void RenderingControls::DrawCullingStats(const Graphics::Scene& scene)
    {
        if (!UI::BeginSection("Culling statistics", FE_ICON_MD_CHART_LINE))
            return;

        const auto* culling =
            scene.GetViewCount() > 0 ? scene.GetView(0)->GetModules().TryFind<Graphics::Culling::ViewModule>() : nullptr;
        if (culling == nullptr || !culling->GetStats().m_isValid)
        {
            UI::Notice(UI::Tone::kNeutral, "No statistics yet");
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

        UI::Caption("Rendered instances per LOD");
        for (uint32_t lodIndex = 0; lodIndex < Graphics::Culling::Stats::kMaxLodCount; ++lodIndex)
        {
            if (stats.m_lodInstances[lodIndex] != 0)
                ImGui::BulletText("LOD %u: %u", lodIndex, stats.m_lodInstances[lodIndex]);
        }
    }


    void RenderingControls::ApplyDebugMode(const Graphics::Scene& scene) const
    {
        for (uint32_t viewIndex = 0; viewIndex < scene.GetViewCount(); ++viewIndex)
            scene.GetView(viewIndex)->SetDebugMode(m_debugMode);
    }


    void RenderingControls::ApplyCullingSettings(const Graphics::Scene& scene) const
    {
        for (uint32_t viewIndex = 0; viewIndex < scene.GetViewCount(); ++viewIndex)
        {
            auto* culling = scene.GetView(viewIndex)->GetModules().TryFind<Graphics::Culling::ViewModule>();
            if (culling != nullptr)
                culling->m_settings = m_cullingSettings;
        }
    }


    void RenderingControls::ApplyShadowSettings(const Graphics::Scene& scene) const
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


    void RenderingControls::DrawFrozenFrustum(const Graphics::Scene& scene)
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
} // namespace FE::GameSample
