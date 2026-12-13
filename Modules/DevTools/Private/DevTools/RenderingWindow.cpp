#include <DevTools/BuiltinCommands.h>
#include <DevTools/RenderingCommands.h>
#include <DevTools/RenderingWindow.h>
#include <Framework/UI/Controls.h>
#include <GameFramework/Components/CameraComponent.h>
#include <GameFramework/Components/PostProcessComponent.h>
#include <Graphics/Assets/TextureStreamer.h>
#include <Graphics/Features/PostProcess/PostProcessVolumesSceneModule.h>
#include <Graphics/Renderer.h>

namespace FE::Commands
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


        bool SliderUIntRow(const char* label, uint32_t* value, const int32_t min, const int32_t max, const char* tooltip)
        {
            int32_t edited = static_cast<int32_t>(*value);
            UI::PropertyRow(label, { .m_tooltip = tooltip });
            if (!UI::SliderInt(Fmt::FixedFormat("##{}", label).c_str(), &edited, min, max))
                return false;

            *value = static_cast<uint32_t>(edited);
            return true;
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


        Graphics::Exposure::Settings* FindExposureSettings(const Graphics::PostProcessProfile& profile)
        {
            for (const Rc<Graphics::PostProcessSettings>& settings : profile.m_modules)
            {
                if (auto* exposure = settings ? Rtti::Cast<Graphics::Exposure::Settings*>(settings.Get()) : nullptr)
                    return exposure;
            }

            return nullptr;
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


    void RenderingWindow::Draw(bool* open)
    {
        const ImGuiViewport* mainViewport = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(ImVec2(mainViewport->WorkPos.x + 16.0f, mainViewport->WorkPos.y + 16.0f), ImGuiCond_FirstUseEver);

        const float width = UI::Scaled(kWindowWidth);
        ImGui::SetNextWindowSize(ImVec2(width, 0.0f), ImGuiCond_FirstUseEver);
        if (ImGui::Begin("Rendering", open))
        {
            const GameFramework::WorldGraphicsSceneService* graphics = FindGraphics();
            const Graphics::View* view = FindView(graphics);

            char framerate[32];
            snprintf(framerate, sizeof(framerate), "%.1f FPS", ImGui::GetIO().Framerate);
            UI::Badge(framerate, UI::Tone::kInfo);
            if (UI::BeginPropertyGrid("General"))
            {
                DrawTextureStreaming();
                CheckboxRow("ImGui demo", &m_isDemoWindowVisible);
                UI::EndPropertyGrid();
            }

            if (graphics != nullptr)
            {
                DrawRenderingSettings(*graphics, view);
                if (view != nullptr)
                {
                    DrawShadowStats(*view);
                    DrawCullingStats(*view);
                    DrawPostProcess(graphics->GetScene(), *view);
                }
            }
            else
            {
                UI::Notice(UI::Tone::kInfo, "The world has no graphics scene");
            }
        }

        ImGui::End();

        if (m_isDemoWindowVisible)
            ImGui::ShowDemoWindow(&m_isDemoWindowVisible);
    }


    void RenderingWindow::DrawFrozenFrustum(ImDrawList& drawList, const ImVec2 origin, const ImVec2 size) const
    {
        const Graphics::View* view = FindView(FindGraphics());
        if (view == nullptr)
            return;

        const auto* culling = view->GetModules().TryFind<Graphics::Culling::ViewModule>();
        if (culling == nullptr || !culling->IsFrozen())
            return;

        const FrustumOverlay overlay{ view->GetViewProjectionMatrix(), origin, size };
        overlay.Draw(drawList, culling->GetFrozenViewProjection());
    }


    void RenderingWindow::DrawTextureStreaming()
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


    void RenderingWindow::DrawRenderingSettings(const GameFramework::WorldGraphicsSceneService& graphics,
                                                const Graphics::View* view) const
    {
        GameFramework::CameraViewSettings settings = graphics.GetCameraViewSettings();
        bool isChanged = false;
        if (UI::BeginPropertyGrid("CameraViews"))
        {
            TextRow("Camera views", Fmt::FixedFormat("{}", graphics.GetScene().GetViewCount()).c_str());
            isChanged |= DrawDebugModeSelector(view, settings.m_debugMode);
            isChanged |= DrawShadowSettings(settings.m_shadows);
            UI::EndPropertyGrid();
        }

        isChanged |= DrawCullingSettings(settings.m_culling);
        if (!isChanged)
            return;

        SetRenderingSettingsCommand command;
        command.m_settings = std::move(settings);
        m_commands->Enqueue(std::move(command));
    }


    bool RenderingWindow::DrawShadowSettings(Graphics::Shadows::Settings& settings)
    {
        bool isChanged = CheckboxRow("Force coarse shadow pages",
                                     &settings.m_forceCoarsePages,
                                     "Use only coarse shadow coverage for the directional light and local lights.\n"
                                     "Fine depth requests and transparent feedback are ignored.");
        isChanged |= CheckboxRow("Screen space directional shadow",
                                 &settings.m_usesScreenSpaceShadow,
                                 "Shadow the directional light with the screen space shadow pass.\n"
                                 "Otherwise shading traces a short ray per pixel.");
        isChanged |= SliderUIntRow("Shadow rays",
                                   &settings.m_rayCount,
                                   1,
                                   16,
                                   "Rays per pixel towards the directional light and each local light.");
        isChanged |= SliderUIntRow("Shadow ray samples", &settings.m_raySampleCount, 1, 16, "Shadow map samples along each ray.");
        isChanged |= SliderFloatRow("Shadow upscale bias",
                                    &settings.m_upscaleLevelBias,
                                    -2.0f,
                                    1.0f,
                                    "%.2f",
                                    nullptr,
                                    "Shadow levels added beyond the output resolution when the view upscales.\n"
                                    "Negative is sharper; each level quadruples the shadow pages.");
        isChanged |= SliderFloatRow("Shadow kernel radius",
                                    &settings.m_maxKernelRadius,
                                    0.0f,
                                    2.0f,
                                    "%.3f",
                                    "m",
                                    "Largest distance around a receiver that its shadow rays cross, which bounds\n"
                                    "the width of penumbrae. Larger radii request more shadow pages.");
        return isChanged;
    }


    Framework::Entity* RenderingWindow::FindCameraEntity(const Graphics::View& view) const
    {
        const Framework::EntityWorld* world = m_commands->GetWorld().GetWorld();
        if (world == nullptr)
            return nullptr;

        Framework::Entity* result = nullptr;
        world->TraverseRoots([&result, &view](Framework::Entity& entity) {
            const auto* camera = entity.FindComponent<const GameFramework::CameraComponent>();
            if (!entity.IsActive() || !camera || camera->m_view.Get() != &view)
                return true;

            result = &entity;
            return false;
        });

        return result;
    }


    const GameFramework::WorldGraphicsSceneService* RenderingWindow::FindGraphics() const
    {
        const Framework::EntityWorld* world = m_commands->GetWorld().GetWorld();
        return world ? world->FindService<GameFramework::WorldGraphicsSceneService>() : nullptr;
    }


    const Graphics::View* RenderingWindow::FindView(const GameFramework::WorldGraphicsSceneService* graphics) const
    {
        if (graphics == nullptr)
            return nullptr;

        return m_view != nullptr ? m_view : FindRenderedView(graphics->GetScene());
    }


    void RenderingWindow::DrawGlobalExposure(const Graphics::View& view)
    {
        const Framework::Entity* camera = FindCameraEntity(view);
        const Rtti::TypeID componentType = Rtti::GetTypeID<GameFramework::PostProcessComponent>();
        const auto* component = camera ? static_cast<const GameFramework::PostProcessComponent*>(
                                             m_commands->GetWorld().GetAuthoredComponent(*camera, componentType))
                                       : nullptr;
        const Graphics::Exposure::Settings* current = component ? FindExposureSettings(component->m_profile) : nullptr;
        if (!current)
            return;

        bool isAutomatic = current->m_automatic.m_value;
        float manualEV100 = current->m_manualEV100.m_value;
        bool isAutomaticChanged = false;
        bool isManualChanged = false;
        bool isManualEditFinished = false;
        if (UI::BeginPropertyGrid("GlobalExposure"))
        {
            isAutomaticChanged = CheckboxRow("Automatic exposure (global)", &isAutomatic);
            isManualChanged = SliderFloatRow("Manual EV100 (global)", &manualEV100, 0.0f, 20.0f, "%.2f", "EV", nullptr);
            isManualEditFinished = ImGui::IsItemDeactivated();
            UI::EndPropertyGrid();
        }

        if (isAutomaticChanged || isManualChanged)
        {
            // The profile copy owns copies of its settings, so editing it leaves the authored component unchanged.
            GameFramework::PostProcessComponent edited = *component;
            Graphics::Exposure::Settings* exposure = FindExposureSettings(edited.m_profile);
            if (isAutomaticChanged)
                exposure->m_automatic = { true, isAutomatic };

            if (isManualChanged)
                exposure->m_manualEV100 = { true, manualEV100 };

            if (isManualChanged && !m_exposureInteraction.IsValid())
                m_exposureInteraction = m_commands->BeginInteraction();

            SetComponentCommand command;
            command.m_entity = camera->GetUuid();
            command.m_component = componentType;
            command.m_value.Emplace<GameFramework::PostProcessComponent>(std::move(edited));
            m_commands->Enqueue(std::move(command), { Source::kUi, isManualChanged ? m_exposureInteraction : InteractionID{} });
        }

        if (isManualEditFinished && m_exposureInteraction.IsValid())
        {
            m_commands->EndInteraction(m_exposureInteraction);
            m_exposureInteraction = {};
        }
    }


    void RenderingWindow::DrawPostProcess(const Graphics::Scene& scene, const Graphics::View& view)
    {
        if (!UI::BeginSection("Post processing", FE_ICON_MD_TUNE, UI::Colors::kTextSecondary, false))
            return;

        const auto* stack = view.GetModules().TryFind<Graphics::PostProcessViewModule>();
        if (!stack)
            return;

        DrawGlobalExposure(view);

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
            volumes->Collect(view.GetCameraTransform().Translation(), influences);
            for (const auto& influence : influences)
                ImGui::Text("Box priority %.0f: %.0f%%", influence.m_volume->m_priority, influence.m_weight * 100);
        }
    }


    bool RenderingWindow::DrawDebugModeSelector(const Graphics::View* view, Env::Name& mode)
    {
        // Names are interned after the environment is initialized.
        const Env::Name lodMode(kLodModeLabel);
        bool isLodColored = mode == lodMode;
        bool isChanged = false;
        if (CheckboxRow("Color meshes by LOD", &isLodColored))
        {
            mode = isLodColored ? lodMode : Env::Name{};
            isChanged = true;
        }

        const char* preview = mode.IsValid() ? mode.c_str() : kLitModeLabel;
        UI::PropertyRow("Debug mode");
        if (!UI::BeginCombo("##DebugMode", preview))
            return isChanged;

        if (ImGui::Selectable(kLitModeLabel, !mode.IsValid()))
        {
            mode = {};
            isChanged = true;
        }

        // Modes are grouped by the module that implements them; views of one scene share their module set.
        if (view != nullptr)
        {
            view->GetModules().ForEachActive([&mode, &isChanged](const Graphics::ViewModuleBase& module) {
                const festd::span<const Env::Name> modes = module.GetDebugModes();
                if (modes.empty())
                    return;

                ImGui::Separator();
                for (const Env::Name moduleMode : modes)
                {
                    if (ImGui::Selectable(moduleMode.c_str(), mode == moduleMode))
                    {
                        mode = moduleMode;
                        isChanged = true;
                    }
                }
            });
        }

        ImGui::EndCombo();
        return isChanged;
    }


    bool RenderingWindow::DrawCullingSettings(Graphics::Culling::Settings& settings)
    {
        if (!UI::BeginSection("Culling", FE_ICON_MD_CAMERA, UI::GetTintColor(Editor::IconTint::kCamera)))
            return false;

        if (!UI::BeginPropertyGrid("CullingSettings"))
            return false;

        bool isChanged = CheckboxRow("Instance frustum culling", &settings.m_instanceFrustumCulling);
        isChanged |= CheckboxRow("Instance occlusion culling", &settings.m_instanceOcclusionCulling);
        isChanged |= CheckboxRow("Meshlet frustum culling", &settings.m_meshletFrustumCulling);
        isChanged |= CheckboxRow("Meshlet occlusion culling", &settings.m_meshletOcclusionCulling);
        isChanged |= CheckboxRow("LOD selection", &settings.m_lodSelection);

        ImGui::BeginDisabled(!settings.m_lodSelection);
        isChanged |= SliderFloatRow("LOD error",
                                    &settings.m_lodErrorThreshold,
                                    0.25f,
                                    32.0f,
                                    "%.2f",
                                    "px",
                                    nullptr,
                                    ImGuiSliderFlags_Logarithmic);
        ImGui::EndDisabled();

        isChanged |= CheckboxRow("Freeze culling camera",
                                 &settings.m_freezeCulling,
                                 "All culling keeps the camera of the frame the freeze started.\n"
                                 "Occlusion culling tests against the depth pyramid captured in that frame.");
        UI::EndPropertyGrid();
        return isChanged;
    }


    void RenderingWindow::DrawStatRow(const char* label, const uint32_t value, const uint32_t total)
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


    void RenderingWindow::DrawShadowStats(const Graphics::View& view)
    {
        if (!UI::BeginSection("Shadow atlas", FE_ICON_COD_LAYERS))
            return;

        const auto* shadows = view.GetModules().TryFind<Graphics::Shadows::ViewModule>();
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


    void RenderingWindow::DrawCullingStats(const Graphics::View& view)
    {
        if (!UI::BeginSection("Culling statistics", FE_ICON_MD_CHART_LINE))
            return;

        const auto* culling = view.GetModules().TryFind<Graphics::Culling::ViewModule>();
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
} // namespace FE::Commands
