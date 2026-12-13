#include <AssetBuilder/AssetPipeline.h>
#include <AssetBuilder/Reflection.gen.h>
#include <Core/IO/Artifact.h>
#include <Core/Utils/Icons.h>
#include <DevTools/BuiltinCommands.h>
#include <DevTools/ValuePathText.h>
#include <Editor/Application.h>
#include <Editor/CameraMovementSystem.h>
#include <Editor/Controls.h>
#include <Editor/Gizmos.h>
#include <Editor/InputAssets.h>
#include <Framework/Application/Core/PlatformEvent.h>
#include <Framework/Application/Core/PlatformMonitor.h>
#include <Framework/Entities/WorldTimeService.h>
#include <Framework/Input/WorldInputService.h>
#include <Framework/UI/Controls.h>
#include <GameFramework/Components/CameraComponent.h>
#include <GameFramework/Components/MeshComponent.h>
#include <GameFramework/Components/TransformComponents.h>
#include <GameFramework/Services/WorldGraphicsSceneService.h>
#include <GameFramework/Systems/CameraSystem.h>
#include <GameFramework/Systems/MeshSystem.h>
#include <GameFramework/Systems/PostProcessSystem.h>
#include <GameFramework/Systems/TransformationSystem.h>
#include <Graphics/Core/ResourcePool.h>
#include <Graphics/Renderer.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace FE::Editor
{
    namespace
    {
        template<class T>
        void RequireSystem(Framework::EntityWorldAsset& definition)
        {
            const auto id = Rtti::GetTypeID<T>();
            if (festd::find(definition.m_systems, id) == definition.m_systems.end())
                definition.m_systems.push_back(id);
        }


        template<class T>
        void RequireService(Framework::EntityWorldAsset& definition)
        {
            for (const auto& service : definition.m_services)
            {
                if (service.m_type == Rtti::GetTypeID<T>())
                    return;
            }

            definition.m_services.push_back(Rtti::GetTypeID<T>());
        }


        festd::ascii_view GetSourceName(const Commands::Source source)
        {
            switch (source)
            {
            case Commands::Source::kUi:
                return "UI";
            case Commands::Source::kConsole:
                return "Console";
            case Commands::Source::kScript:
                return "Script";
            case Commands::Source::kKeyBinding:
                return "Key binding";
            case Commands::Source::kAgent:
                return "Agent";
            case Commands::Source::kTest:
                return "Test";
            }

            return "Unknown";
        }
    } // namespace


    Framework::EntityID Application::GetSelection()
    {
        const auto* entity = GetWorld().Find(m_commands.GetSelection().GetPrimary(), false);
        return entity ? entity->GetID() : Framework::EntityID{};
    }


    void Application::Select(const Framework::EntityID entity)
    {
        Commands::SetSelectionCommand command;
        if (const auto* selected = GetWorld().Find(entity))
            command.m_entities.push_back(selected->GetUuid());

        m_commands.Enqueue(std::move(command));
    }


    bool Application::Initialize(const GameFramework::ApplicationSettings& settings)
    {
        m_assetDirectory = IO::GetAbsolutePath(settings.m_assetDirectory);

        // The extension attaches the host to every world this application opens and drains it before world updates.
        AddExtension(m_commandExtension);
        m_assetPipeline.m_outputDirectory = m_assetDirectory;
        m_commands.SetAssetBuildService(&m_assetPipeline);

        // Scripts resume after the command host drained the requests of the frame.
        const Scripting::ModuleAlias aliases[] = { { "project", m_assetDirectory } };
        Commands::ScriptHostDesc scriptDesc;
        scriptDesc.m_aliases = aliases;
        m_scripts = festd::make_unique<Commands::ScriptHost>(m_commands, scriptDesc);
        AddExtension(*m_scripts);
        m_console = festd::make_unique<Commands::ConsoleWindow>(m_consoleSink, *m_scripts);
        m_console->SetHistoryFile(IO::Directory::GetExecutableDirectory() / "editor-console-history.txt");
        m_keyBindings = festd::make_unique<Commands::KeyBindings>(*m_scripts);
        RegisterKeyBindings();

        if (!m_mcpDirectory.empty())
        {
            Commands::McpServerDesc mcpDesc;
            mcpDesc.m_instanceDirectory = m_mcpDirectory;
            mcpDesc.m_projectFile = m_mcpProjectFile;
            mcpDesc.m_log = &m_consoleSink;
            mcpDesc.m_host = &m_viewportCapture;
            m_mcp = festd::make_unique<Commands::McpServer>(*m_scripts, mcpDesc);
            AddExtension(*m_mcp);

            festd::string error;
            if (!m_mcp->Start(error))
                Logger::LogError("MCP: {}", error);
        }

        auto editorSettings = settings;
        editorSettings.m_startPaused = true;
        if (!GameFramework::Application::Initialize(editorSettings))
            return false;

        ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_DockingEnable;
        m_imguiSettingsFile = IO::Directory::GetExecutableDirectory() / "editor.ini";
        ImGui::GetIO().IniFilename = m_imguiSettingsFile.data();
        m_assets.Refresh(m_assetDirectory);
        return true;
    }


    bool Application::AssetPipelineService::BuildAsset(const IO::Path& assetFile)
    {
        CallLinkerAnchor_AssetBuilder();

        AssetBuilder::BuildAssetSettings settings;
        settings.m_assetFile = assetFile;
        settings.m_outputDirectory = m_outputDirectory;
        return AssetBuilder::BuildAsset(settings);
    }


    void Application::PrepareWorldDefinition(Framework::EntityWorldAsset& definition)
    {
        m_sourceDefinition = definition;
        RequireService<Framework::WorldTimeService>(definition);
        RequireService<Input::WorldInputService>(definition);
        RequireService<GameFramework::WorldGraphicsSceneService>(definition);
        RequireSystem<GameFramework::TransformationSystem>(definition);
        RequireSystem<GameFramework::CameraSystem>(definition);
        RequireSystem<GameFramework::MeshSystem>(definition);
        RequireSystem<GameFramework::PostProcessSystem>(definition);

        m_initialCamera = Transform::Translation(Vector3(0, 2, -6));
        for (const auto& registry : definition.m_registries)
        {
            for (const auto& entity : registry.m_entities.m_entities)
            {
                bool camera = false;
                const GameFramework::TransformComponent* transform = nullptr;
                for (const auto& component : entity.m_components)
                {
                    camera |= component.Is<GameFramework::CameraComponent>();
                    if (const auto* candidate = component.TryGet<GameFramework::TransformComponent>())
                        transform = candidate;
                }

                if (camera && transform)
                {
                    m_initialCamera = transform->m_local;
                    return;
                }
            }
        }
    }


    void Application::OnWorldLoaded()
    {
        auto& world = GetWorld();
        world.AddSystem(m_cameraMovement);
        world.AddSystem(m_selection);
        world.AddSystem(m_lightVisualization);
        m_editorSystemsRegistered = true;
        m_gizmo.LoadMeshes();
        m_inputContext =
            world.FindService<Input::WorldInputService>()->Activate(IO::Link<Input::MappingTable>(InputAssets::kMappings),
                                                                    100,
                                                                    true);
        auto& registry = world.CreateRegistry();
        registry.SetTransient(true);

        m_cameraUuid = Uuid::Random();

        Framework::EntityCommandList commands(world);
        const auto camera = commands.CreateEntity(registry, Env::Name("Editor Camera"), m_cameraUuid);
        commands.AddComponent(camera, GameFramework::TransformComponent{ m_initialCamera });
        commands.AddComponent<GameFramework::CameraComponent>(camera);
        CameraMovementComponent movement;
        movement.m_movement.m_moveAction = IO::Link<Input::Action>(InputAssets::kMove);
        movement.m_movement.m_elevateAction = IO::Link<Input::Action>(InputAssets::kElevate);
        movement.m_movement.m_lookAction = IO::Link<Input::Action>(InputAssets::kLook);
        movement.m_speedUpAction = IO::Link<Input::Action>(InputAssets::kSpeedUp);
        commands.AddComponent(camera, movement);
        commands.SetActive(camera, true);
        world.Submit(std::move(commands));

        // Startup may still be waiting for world assets; normal paused updates continue its lifecycle.
        world.CommitBootstrap();

        // Saving needs the asset file of the world, which the asset browser knows.
        m_worldName.clear();
        for (const AssetEntry& asset : m_assets.GetAssets())
        {
            if (asset.m_id != GetWorldAsset())
                continue;

            m_commands.GetWorld().SetSource(asset.m_path, asset.m_id, m_sourceDefinition);
            m_worldName = asset.m_name;
            Logger::LogInfo("Editing {}", asset.m_path);
            break;
        }
    }


    bool Application::CanSave() const
    {
        return m_commandExtension.IsAttached() && m_commands.GetWorld().HasSource();
    }


    void Application::UpdateWindowTitle()
    {
        const char* applicationName = Env::GetApplicationInfo().m_name;
        const bool isDirty = CanSave() && m_commands.GetHistory().IsDirty();
        festd::string title = m_worldName.empty() ? festd::string(applicationName)
                                                  : Fmt::Format("{}{} - {}", m_worldName, isDirty ? "*" : "", applicationName);
        if (title == m_windowTitle)
            return;

        m_windowTitle = std::move(title);
        m_mainWindow->SetTitle(m_windowTitle);
    }


    void Application::OnWorldUnloading()
    {
        m_serviceSettingsError.clear();

        // Shutdown unloads the world after rendering joined and before the device goes away.
        m_viewportCapture.Release();

        // The command host drops the history of this world; open interactions and gizmo drags refer to its entities.
        m_inspectorInteraction = {};
        m_gizmoInteraction = {};
        m_entityNameOwner = Uuid::kNull;
        m_gizmo.Reset();
        m_gizmo.ReleaseMeshes();
        m_lightVisualization.m_view = nullptr;
        m_cameraUuid = Uuid::kNull;
        if (m_editorSystemsRegistered)
        {
            auto& world = GetWorld();
            world.FindService<Input::WorldInputService>()->Deactivate(m_inputContext);
            world.RemoveSystem(m_lightVisualization);
            world.RemoveSystem(m_selection);
            world.RemoveSystem(m_cameraMovement);
            m_editorSystemsRegistered = false;
        }

        m_selection.Reset();
        m_viewportTexture.Reset();
    }


    Graphics::View* Application::GetEditorView()
    {
        const auto* camera = GetWorld().Find(m_cameraUuid);
        if (!camera)
            return nullptr;

        const auto* component = camera->FindComponent<const GameFramework::CameraComponent>();
        return component ? component->m_view.Get() : nullptr;
    }


    bool Application::Pick(const Vector2 position)
    {
        auto* view = GetEditorView();
        if (!view || position.x < 0 || position.y < 0 || position.x >= 1 || position.y >= 1)
            return false;

        auto* selection = SelectionViewModule::TryFind(view);
        if (!selection || selection->IsPickPending())
            return false;

        selection->RequestPick(Vector2UInt(static_cast<uint32_t>(position.x * m_viewportSize.x),
                                           static_cast<uint32_t>(position.y * m_viewportSize.y)));
        return true;
    }


    void Application::SetStartupScript(const festd::string_view path, const bool exitWhenDone)
    {
        m_startupScript = path;
        m_exitAfterStartupScript = exitWhenDone;
    }


    void Application::RegisterKeyBindings()
    {
        Commands::KeyBindings& bindings = *m_keyBindings;
        bindings.AddAction("world.open", [this] {
            m_openWorldDialog = true;
        });
        bindings.AddAction("console.toggle", [this] {
            m_consoleVisible = !m_consoleVisible;
            if (m_consoleVisible)
                m_console->FocusInput();
        });
        bindings.AddAction("gizmo.translate", [this] {
            m_gizmo.SetMode(GizmoMode::kTranslate);
        });
        bindings.AddAction("gizmo.rotate", [this] {
            m_gizmo.SetMode(GizmoMode::kRotate);
        });
        bindings.AddAction("gizmo.scale", [this] {
            m_gizmo.SetMode(GizmoMode::kScale);
        });

        const Env::Name global{ "global" };
        bindings.Bind(global, "Ctrl+Z", "history.undo");
        bindings.Bind(global, "Ctrl+Y", "history.redo");
        bindings.Bind(global, "Ctrl+Shift+Z", "history.redo");
        bindings.Bind(global, "Ctrl+S", "world.save", "world.canSave");
        bindings.Bind(global, "Ctrl+O", "world.open");
        bindings.Bind(global, "`", "console.toggle");

        constexpr festd::string_view kDestroySelection = "entity.destroy(sel())";
        for (const char* context : { "hierarchy", "viewport" })
        {
            bindings.SetLayer(Env::Name{ context }, 10);
            bindings.Bind(Env::Name{ context }, "Delete", kDestroySelection, "selection.any", "Destroy entity");
        }

        // While the right mouse button is held, the same keys fly the camera.
        const Env::Name viewport{ "viewport" };
        bindings.Bind(viewport, "W", "gizmo.translate", "not viewport.flying");
        bindings.Bind(viewport, "E", "gizmo.rotate", "not viewport.flying");
        bindings.Bind(viewport, "R", "gizmo.scale", "not viewport.flying");

        // An open popup owns the keyboard.
        bindings.SetLayer(Env::Name{ "popup" }, 1000, true);

        const IO::Path overrideFile = IO::Directory::GetExecutableDirectory() / "editor-keybindings.luau";
        if (!IO::File::Exists(overrideFile))
            return;

        festd::string error;
        if (!bindings.LoadOverrideFile(overrideFile, error))
            Logger::LogError("{}", error);
    }


    void Application::UpdateKeyBindings()
    {
        Commands::KeyContext& context = m_keyBindings->GetContext();
        context.Clear();
        context.m_isTextInput = ImGui::GetIO().WantTextInput;

        const auto addTag = [&context](const bool isActive, const char* tag) {
            if (isActive)
                context.AddTag(Env::Name{ tag });
        };

        addTag(m_viewportFocused, "viewport");
        addTag(m_worldFocused, "hierarchy");
        addTag(m_entityFocused, "inspector");
        addTag(m_consoleVisible && m_console->IsFocused(), "console");
        addTag(ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId), "popup");

        const uint32_t selected = m_commands.GetSelection().GetSelection().size();
        context.SetFact("selection.any", selected > 0);
        context.SetFact("selection.single", selected == 1);
        context.SetFact("selection.count", static_cast<double>(selected));
        context.SetFact("viewport.focused", m_viewportFocused);
        context.SetFact("viewport.hovered", m_viewportHovered);
        context.SetFact("viewport.flying", m_viewportFocused && ImGui::IsMouseDown(ImGuiMouseButton_Right));
        context.SetFact("world.canSave", CanSave());

        for (const Framework::Core::PlatformEvent& event : m_platformApplication->GetEvents())
        {
            const bool isKey = event.m_type == Framework::Core::PlatformEventType::kKeyboardKeyDown
                || event.m_type == Framework::Core::PlatformEventType::kKeyboardKeyUp;
            if (event.m_type == Framework::Core::PlatformEventType::kWindowUnfocus)
            {
                // Releases of keys held now go to other windows.
                m_pendingKeys.clear();
                m_keyBindings->ReleaseKeys();
            }
            else if (isKey)
            {
                const bool isDown = event.m_type == Framework::Core::PlatformEventType::kKeyboardKeyDown;
                m_pendingKeys.push_back({ event.m_keyboardKeyPayload.m_key, isDown });
            }
        }
    }


    festd::string Application::GetShortcut(const festd::string_view run) const
    {
        festd::string shortcut;
        m_keyBindings->FindShortcut(run, shortcut);
        return shortcut;
    }


    void Application::UpdateStartupScript()
    {
        if (!m_startupScriptID.IsValid())
        {
            if (m_startupScript.empty() || !IsWorldReady())
                return;

            festd::string error;
            m_startupScriptID = m_scripts->RunFile(m_startupScript, error);
            m_startupScript.clear();
            if (!m_startupScriptID.IsValid())
            {
                Logger::LogError("{}", error);
                if (m_exitAfterStartupScript)
                    RequestExit(1);

                return;
            }
        }

        const Commands::ScriptState state = m_scripts->GetState(m_startupScriptID);
        if (state == Commands::ScriptState::kRunning)
            return;

        if (m_exitAfterStartupScript)
            RequestExit(state == Commands::ScriptState::kFinished ? 0 : 1);

        m_startupScriptID = {};
        m_exitAfterStartupScript = false;
    }


    void Application::BeforeWorldUpdate()
    {
        UpdateStartupScript();

        // Bindings run commands and scripts, so they wait for the safe point after the UI frame that saw the keys. The edits
        // that frame queued apply first, e.g. so Ctrl+S saves the last inspector change.
        m_commands.Drain();
        m_keyBindings->Dispatch(m_pendingKeys);
        m_pendingKeys.clear();

        // The frame loop already joined scene reads; view modules finished pass setup before the scene was released.
        auto* view = GetEditorView();
        m_lightVisualization.m_view = view;
        if (!view)
            return;

        auto* stack = view->GetModules().TryFind<Graphics::PostProcessViewModule>();
        if (!stack)
            return;

        if (!stack->TryFind<SelectionViewModule>())
            stack->Add<SelectionViewModule>();

        // The command host drains after this hook, so the picked selection applies before this frame's world update.
        uint32_t picked = 0;
        if (stack->Find<SelectionViewModule>().ConsumePick(picked))
            Select(m_selection.FindEntity(picked));

        m_cameraMovement.m_inputEnabled = m_viewportHovered && m_viewportFocused;
        m_cameraMovement.m_viewportSize = m_viewportSize;
        m_selection.m_selected = GetSelection();
        m_selection.m_view = view;
        const auto* selected = GetWorld().Find(GetSelection());
        m_lightVisualization.m_selected = selected ? selected->GetID() : Framework::EntityID{};
    }


    void Application::ScheduleWorldUpdate(Framework::EntityWorld& world)
    {
        GameFramework::Application::ScheduleWorldUpdate(world);
        world.SchedulePhase(Phases::Selection);
    }


    void Application::DrawEntity(Framework::Entity& entity, const uint32_t depth)
    {
        if (entity.GetRegistry().IsTransient() || depth > 128)
            return;

        ImGui::PushID(Fmt::FixedFormat("{}", entity.GetUuid()).c_str());
        ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow;
        if (!entity.GetFirstChild())
            flags |= ImGuiTreeNodeFlags_Leaf;

        if (m_commands.GetSelection().IsSelected(entity.GetUuid()))
            flags |= ImGuiTreeNodeFlags_Selected;

        // The entity shows the icon of the component that best describes it; inactive entities are dimmed.
        const Rtti::Type* iconType = FindEntityIconType(GetWorld().GetComponents(entity));
        const festd::inline_string icon(iconType ? GetIcon(iconType) : festd::ascii_view{ FE_ICON_MD_CURSOR_DEFAULT });
        const bool isActive = entity.IsActive();
        ImU32 iconColor = iconType ? GetIconColor(iconType) : UI::Colors::kTextMuted;
        if (!isActive)
            iconColor = UI::Colors::kTextDisabled;

        const bool expanded = UI::TreeRow("##Entity",
                                          icon.c_str(),
                                          iconColor,
                                          entity.GetName().IsValid() ? entity.GetName().c_str() : "Entity",
                                          flags,
                                          isActive ? UI::Colors::kText : UI::Colors::kTextDisabled);
        if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
            Select(entity.GetID());

        if (ImGui::BeginPopupContextItem("EntityContext"))
        {
            if (ImGui::MenuItem(FE_ICON_MD_CURSOR_DEFAULT " Create Child"))
            {
                Commands::CreateEntityCommand command;
                command.m_name = Env::Name("Entity");
                command.m_parent = entity.GetUuid();
                m_commands.Enqueue(std::move(command));
            }

            if (ImGui::MenuItem(FE_ICON_COD_TRASH " Destroy", "Delete"))
            {
                Commands::DestroyEntityCommand command;
                command.m_entity = entity.GetUuid();
                m_commands.Enqueue(std::move(command));
            }

            ImGui::EndPopup();
        }

        if (expanded)
        {
            for (auto* child = entity.GetFirstChild(); child; child = child->GetNextSibling())
                DrawEntity(*child, depth + 1);

            ImGui::TreePop();
        }

        ImGui::PopID();
    }


    void Application::DrawWorldWindow()
    {
        if (ImGui::Begin("World"))
        {
            GetWorld().TraverseRoots([this](Framework::Entity& entity) {
                DrawEntity(entity, 0);
                return true;
            });

            constexpr ImGuiPopupFlags kBackgroundPopup = ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems;
            if (ImGui::BeginPopupContextWindow("WorldContext", kBackgroundPopup))
            {
                if (ImGui::MenuItem(FE_ICON_MD_CURSOR_DEFAULT " Create Entity"))
                {
                    Commands::CreateEntityCommand command;
                    command.m_name = Env::Name("Entity");
                    m_commands.Enqueue(std::move(command));
                }

                ImGui::EndPopup();
            }
        }

        m_worldFocused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
        ImGui::End();
    }


    void Application::DrawEntityWindow()
    {
        const bool isEntityWindowVisible = ImGui::Begin("Entity");
        m_entityFocused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
        if (isEntityWindowVisible)
        {
            if (auto* entity = GetWorld().Find(m_commands.GetSelection().GetPrimary(), false))
            {
                DrawEntityHeader(*entity);
                for (const auto* component : GetWorld().GetComponents(*entity))
                    DrawComponent(*entity, *component);
            }
        }

        ImGui::End();
    }


    void Application::DrawEntityHeader(Framework::Entity& entity)
    {
        // The name buffer follows the entity unless the user is typing into it.
        if (m_entityNameOwner != entity.GetUuid() || !ImGui::IsAnyItemActive())
        {
            const Env::Name name = entity.GetName();
            const uint32_t length = Math::Min<uint32_t>(name.size(), sizeof(m_entityName) - 1);
            if (length > 0)
                memcpy(m_entityName, name.c_str(), length);

            m_entityName[length] = 0;
            m_entityNameOwner = entity.GetUuid();
        }

        bool active = entity.IsActive();
        if (UI::Checkbox("##Active", &active))
        {
            Commands::SetActiveCommand command;
            command.m_entity = entity.GetUuid();
            command.m_active = active;
            m_commands.Enqueue(std::move(command));
        }

        ImGui::SetItemTooltip("Active");

        const Rtti::Type* iconType = FindEntityIconType(GetWorld().GetComponents(entity));
        const festd::inline_string icon(iconType ? GetIcon(iconType) : festd::ascii_view{ FE_ICON_MD_CURSOR_DEFAULT });
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Text, iconType ? GetIconColor(iconType) : UI::Colors::kTextMuted);
        ImGui::TextUnformatted(icon.c_str());
        ImGui::PopStyleColor();

        ImGui::SameLine();
        ImGui::SetNextItemWidth(-FLT_MIN);
        {
            const UI::FontScope font(UI::Font::kSemiBold);
            ImGui::InputText("##Name", m_entityName, sizeof(m_entityName));
        }

        if (ImGui::IsItemDeactivatedAfterEdit())
        {
            Commands::RenameEntityCommand command;
            command.m_entity = entity.GetUuid();
            command.m_name = m_entityName[0] ? Env::Name(std::string_view(m_entityName)) : Env::Name::kEmpty;
            m_commands.Enqueue(std::move(command));
        }

        ImGui::Spacing();
    }


    void Application::EndInspectorInteraction()
    {
        // Controls edit while they are active; the interaction ends after the edit made by releasing the control.
        if (!m_inspectorInteraction.IsValid() || ImGui::IsAnyItemActive())
            return;

        m_commands.EndInteraction(m_inspectorInteraction);
        m_inspectorInteraction = {};
    }


    void Application::DrawComponent(Framework::Entity& entity, const Framework::EntityComponentInfo& component)
    {
        const Rtti::Type& type = *component.m_type;
        const festd::inline_string label = GetDisplayName(type);
        const festd::inline_string icon(GetIcon(&type));
        ImGui::PushID(Fmt::FixedFormat("{}", type.m_id).c_str());
        const auto popID = festd::defer([] {
            ImGui::PopID();
        });

        if (!UI::BeginSection(label.c_str(), icon.c_str(), GetIconColor(&type)))
            return;

        // Controls show the authored value: a replacement that waits for its assets, otherwise the live value.
        const void* live = entity.FindComponent(type.m_id);
        const void* value = m_commands.GetWorld().GetAuthoredComponent(entity, type.m_id);
        const bool readOnly = component.m_policy.m_transient || !type.m_copyConstructor || !type.m_destructor;

        InspectorEdit edit;
        const InspectorContext context{ m_assets.GetAssets() };
        if (!DrawReflectedValue(type, value, edit, context, readOnly, live))
            return;

        // Edits past a validation limit are clamped to it; invalid results that cannot be clamped are dropped.
        Rtti::Any edited;
        if (!Commands::CopyAuthored(type, value, edited) || !edit.ApplyValid(type, edited.GetValue()))
            return;

        // Only the edited value travels, so the history records it rather than the whole component.
        Commands::SetComponentCommand command;
        const Rtti::ValueRef changed = Rtti::ResolvePath(type, edited.GetValue(), edit.m_path);
        const bool hasPath = changed && Commands::FormatValuePath(type, edited.GetValue(), edit.m_path, command.m_path);
        if (hasPath)
        {
            command.m_value.Copy(*changed.m_type, changed.m_value);
        }
        else
        {
            command.m_path.clear();
            command.m_value = std::move(edited);
        }

        if (!m_inspectorInteraction.IsValid())
            m_inspectorInteraction = m_commands.BeginInteraction();

        command.m_entity = entity.GetUuid();
        command.m_component = type.m_id;
        m_commands.Enqueue(std::move(command), { Commands::Source::kUi, m_inspectorInteraction });
    }


    void Application::DrawServicesWindow()
    {
        if (ImGui::Begin("Services"))
        {
            for (Framework::WorldService* service : GetWorld().GetServices())
            {
                const Rtti::Type& type = service->RTTI_GetDynamicType();
                ImGui::PushID(service);
                const festd::inline_string label = GetDisplayName(type);
                const festd::inline_string icon(GetIcon(&type));
                if (UI::BeginSection(label.c_str(), icon.c_str(), GetIconColor(&type)))
                {
                    void* object = service->RTTI_GetDynamicObject();
                    Rtti::Any settings;
                    if (type.m_captureConfiguration)
                        settings = type.m_captureConfiguration(object);

                    if (!settings.HasValue())
                    {
                        ImGui::TextDisabled("No settings");
                    }
                    else
                    {
                        const bool readOnly = type.m_applyConfiguration == nullptr;
                        if (readOnly)
                            UI::Notice(UI::Tone::kInfo, "These settings apply when the world starts.");

                        const Rtti::Type& configurationType = *settings.GetType();
                        InspectorEdit edit;
                        const InspectorContext context{ m_assets.GetAssets() };
                        if (DrawReflectedValue(configurationType, settings.GetValue(), edit, context, readOnly) && !readOnly)
                        {
                            if (edit.ApplyValid(configurationType, settings.GetValue()))
                            {
                                if (!m_inspectorInteraction.IsValid())
                                    m_inspectorInteraction = m_commands.BeginInteraction();

                                Commands::SetServiceCommand command;
                                command.m_service = type.m_id;
                                command.m_configuration = std::move(settings);
                                m_commands.Enqueue(std::move(command), { Commands::Source::kUi, m_inspectorInteraction });
                                m_serviceSettingsError.clear();
                            }
                            else if (configurationType.m_validate && !configurationType.m_validate(settings.GetValue()))
                            {
                                // A drag that stays at a clamped limit changes nothing and is not an error.
                                m_serviceSettingsError = "Settings were rejected. Check the parameter ranges.";
                            }
                        }
                    }
                }

                ImGui::PopID();
            }

            if (!m_serviceSettingsError.empty())
                UI::Notice(UI::Tone::kError, m_serviceSettingsError.c_str());
        }

        ImGui::End();
    }


    void Application::DrawViewport()
    {
        m_viewportHovered = false;
        m_viewportFocused = false;
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        if (ImGui::Begin("Main Viewport") && GetEditorView())
        {
            const ImVec2 available = ImGui::GetContentRegionAvail();
            if (available.x >= 1 && available.y >= 1)
            {
                m_viewportSize = Vector2UInt(static_cast<uint32_t>(available.x), static_cast<uint32_t>(available.y));
                if (!m_viewportTexture || m_viewportTexture->GetDesc().GetSize2D() != m_viewportSize)
                {
                    Graphics::Renderer::Get().WaitForRender();
                    m_viewportTexture = Graphics::Core::Texture::Create(GetDevice(),
                                                                        "EditorViewport",
                                                                        Graphics::Core::Format::kR8G8B8A8_UNORM,
                                                                        m_viewportSize);

                    // Committed here rather than by the first frame graph that uses it, so screenshots can copy it.
                    Graphics::Core::ResourceCommitParams commit;
                    commit.m_bindFlags = Graphics::Core::BarrierAccessFlags::kRenderTarget
                        | Graphics::Core::BarrierAccessFlags::kShaderRead | Graphics::Core::BarrierAccessFlags::kShaderWrite
                        | Graphics::Core::BarrierAccessFlags::kCopySource;
                    commit.m_memory = Graphics::Core::ResourceMemory::kDeviceLocal;
                    Graphics::Renderer::Get().GetResourcePool()->CommitTextureMemory(m_viewportTexture.Get(), commit);
                }

                const ImVec2 origin = ImGui::GetCursorScreenPos();
                ImGui::Image(static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(m_viewportTexture.Get())), available);
                m_viewportHovered = ImGui::IsItemHovered();
                m_viewportFocused = ImGui::IsWindowFocused();
                if (m_viewportHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right))
                {
                    ImGui::SetWindowFocus();
                    m_viewportFocused = true;
                }

                m_rendering.DrawFrozenFrustum(*ImGui::GetWindowDrawList(), origin, available);
                if (auto* view = GetEditorView())
                {
                    const Vector2 viewportOrigin(origin.x, origin.y);
                    const Vector2 viewportSize(available.x, available.y);
                    bool gizmo = false;
                    if (auto* selected = GetWorld().Find(GetSelection()))
                        gizmo = m_gizmo.Draw(*selected, *view, viewportOrigin, viewportSize);

                    EnqueueGizmoEdit(gizmo);

                    if (m_viewportHovered && !gizmo && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
                    {
                        const ImVec2 mouse = ImGui::GetMousePos();
                        if (auto* selection = SelectionViewModule::TryFind(view))
                        {
                            selection->RequestPick(Vector2UInt(static_cast<uint32_t>(mouse.x - origin.x),
                                                               static_cast<uint32_t>(mouse.y - origin.y)));
                        }
                    }
                }
            }
        }

        ImGui::End();
        ImGui::PopStyleVar();
    }


    void Application::DrawToolbar()
    {
        constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings;

        const ImGuiStyle& style = ImGui::GetStyle();
        const float height = ImGui::GetFrameHeight() + style.FramePadding.y * 2.0f;
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(style.WindowPadding.x, style.FramePadding.y));
        const bool isVisible = ImGui::BeginViewportSideBar("##Toolbar", ImGui::GetMainViewport(), ImGuiDir_Up, height, kFlags);
        ImGui::PopStyleVar();
        if (isVisible)
            DrawGizmoModeButtons();

        ImGui::End();
    }


    void Application::DrawGizmoModeButtons()
    {
        struct ModeButton final
        {
            GizmoMode m_mode;
            const char* m_icon;
            const char* m_name;
            const char* m_run;
        };

        constexpr ModeButton kButtons[] = { { GizmoMode::kTranslate, FE_ICON_MD_CURSOR_MOVE, "Move", "gizmo.translate" },
                                            { GizmoMode::kRotate, FE_ICON_MD_ROTATE_3D_VARIANT, "Rotate", "gizmo.rotate" },
                                            { GizmoMode::kScale, FE_ICON_MD_RESIZE, "Scale", "gizmo.scale" } };

        for (const ModeButton& button : kButtons)
        {
            if (&button != kButtons)
                ImGui::SameLine();

            const festd::string shortcut = GetShortcut(button.m_run);
            const auto tooltip =
                shortcut.empty() ? Fmt::FixedFormat("{}", button.m_name) : Fmt::FixedFormat("{} ({})", button.m_name, shortcut);
            if (UI::IconButton(button.m_icon, tooltip.c_str(), m_gizmo.GetMode() == button.m_mode))
                m_gizmo.SetMode(button.m_mode);
        }
    }


    void Application::EnqueueGizmoEdit(const bool isDragging)
    {
        GizmoEdit edit;
        const auto* target = m_gizmo.ConsumePendingEdit(edit) ? GetWorld().Find(edit.m_entity) : nullptr;
        if (target)
        {
            if (!m_gizmoInteraction.IsValid())
                m_gizmoInteraction = m_commands.BeginInteraction();

            Commands::SetComponentCommand command;
            command.m_entity = target->GetUuid();
            if (edit.m_hasScale)
            {
                command.m_component = Rtti::GetTypeID<GameFramework::NonUniformScaleComponent>();
                command.m_path = "scale";
                command.m_value.Emplace<Vector3>(edit.m_scale);
            }
            else
            {
                command.m_component = Rtti::GetTypeID<GameFramework::TransformComponent>();
                command.m_path = "local";
                command.m_value.Emplace<Transform>(edit.m_local);
            }

            m_commands.Enqueue(std::move(command), { Commands::Source::kUi, m_gizmoInteraction });
        }

        if (!isDragging && m_gizmoInteraction.IsValid())
        {
            m_commands.EndInteraction(m_gizmoInteraction);
            m_gizmoInteraction = {};
        }
    }


    void Application::DrawEditMenu()
    {
        const Commands::History& history = m_commands.GetHistory();
        if (ImGui::MenuItem(FE_ICON_MD_UNDO " Undo", GetShortcut("history.undo").c_str(), false, history.CanUndo()))
            m_commands.Enqueue(Commands::UndoCommand{});

        if (ImGui::MenuItem(FE_ICON_MD_REDO " Redo", GetShortcut("history.redo").c_str(), false, history.CanRedo()))
            m_commands.Enqueue(Commands::RedoCommand{});

        ImGui::Separator();
        ImGui::MenuItem(FE_ICON_COD_HISTORY " History", nullptr, &m_historyVisible);
    }


    void Application::DrawWindowMenu()
    {
        const bool isConsoleToggled =
            ImGui::MenuItem(FE_ICON_MD_CONSOLE " Console", GetShortcut("console.toggle").c_str(), &m_consoleVisible);
        if (isConsoleToggled && m_consoleVisible)
            m_console->FocusInput();

        ImGui::MenuItem(FE_ICON_COD_HISTORY " History", nullptr, &m_historyVisible);
        ImGui::MenuItem(FE_ICON_MD_TUNE " Rendering", nullptr, &m_renderingVisible);
    }


    void Application::DrawHistoryWindow()
    {
        if (!m_historyVisible)
            return;

        if (ImGui::Begin("History", &m_historyVisible))
        {
            const Commands::History& history = m_commands.GetHistory();
            ImGui::TextDisabled("%u KiB", static_cast<uint32_t>(history.GetByteSize() / 1024));
            ImGui::Separator();
            history.VisitTransactions([](const Commands::TransactionInfo& transaction) {
                const festd::ascii_view source = GetSourceName(transaction.m_source);
                ImGui::BeginDisabled(transaction.m_isUndone);
                ImGui::TextUnformatted(transaction.m_label.IsValid() ? transaction.m_label.c_str() : "");
                ImGui::SameLine();
                ImGui::TextDisabled("(%.*s)", static_cast<int32_t>(source.size()), source.data());
                ImGui::EndDisabled();
                return true;
            });
        }

        ImGui::End();
    }


    void Application::DrawOpenWorld()
    {
        if (m_openWorldDialog)
        {
            ImGui::OpenPopup("Open World");
            m_openWorldDialog = false;
        }

        ImGui::SetNextWindowSize(ImVec2(UI::Scaled(640.0f), UI::Scaled(440.0f)), ImGuiCond_Appearing);
        if (!ImGui::BeginPopupModal("Open World", nullptr))
            return;

        const float openWidth = ImGui::CalcTextSize("Open").x + ImGui::GetStyle().FramePadding.x * 2.0f;
        ImGui::SetNextItemWidth(-(openWidth + ImGui::GetStyle().ItemSpacing.x));
        ImGui::InputTextWithHint("##WorldPath", "World .asset path", m_worldPath, sizeof(m_worldPath));
        ImGui::SameLine();
        if (UI::Button("Open", UI::ButtonKind::kPrimary))
        {
            const IO::Path path = m_assetDirectory / m_worldPath;

            const IO::AssetID world = AssetBrowser::ReadAssetFile(path, Rtti::GetTypeID<Framework::EntityWorldAsset>());
            m_openFailed = !world.IsValid() || !OpenWorld(world);
            if (!m_openFailed)
                ImGui::CloseCurrentPopup();
        }

        if (m_openFailed)
            UI::Notice(UI::Tone::kError, "Choose a world .asset file with cooked artifacts in this project.");

        ImGui::Separator();
        if (const auto world = m_assets.Draw(Rtti::GetTypeID<Framework::EntityWorldAsset>(), true); world.IsValid())
        {
            OpenWorld(world);
            ImGui::CloseCurrentPopup();
        }

        if (UI::Button("Cancel", UI::ButtonKind::kGhost))
            ImGui::CloseCurrentPopup();

        ImGui::EndPopup();
    }


    void Application::DrawImGuiWindows()
    {
        UpdateWindowTitle();
        m_rendering.SetView(GetEditorView());

        if (ImGui::BeginMainMenuBar())
        {
            if (ImGui::BeginMenu("File"))
            {
                if (ImGui::MenuItem(FE_ICON_COD_FOLDER_OPENED " Open...", GetShortcut("world.open").c_str()))
                    m_openWorldDialog = true;

                if (ImGui::MenuItem(FE_ICON_COD_SAVE " Save", GetShortcut("world.save").c_str(), false, CanSave()))
                    m_commands.Enqueue(Commands::SaveWorldCommand{});

                if (ImGui::MenuItem(FE_ICON_COD_REFRESH " Refresh Assets"))
                    m_assets.Refresh(m_assetDirectory);

                ImGui::EndMenu();
            }

            if (ImGui::BeginMenu("Edit"))
            {
                DrawEditMenu();
                ImGui::EndMenu();
            }

            if (ImGui::BeginMenu("Window"))
            {
                DrawWindowMenu();
                ImGui::EndMenu();
            }

            DrawGameEditorMenu();
            ImGui::EndMainMenuBar();
        }

        DrawToolbar();

        const ImGuiID dock = ImGui::GetID("FerrumEditorDock2");
        const bool needsLayout = ImGui::DockBuilderGetNode(dock) == nullptr;
        ImGui::DockSpaceOverViewport(dock);
        if (needsLayout)
        {
            ImGui::DockBuilderSetNodeSize(dock, ImGui::GetMainViewport()->WorkSize);
            ImGuiID center = dock;
            ImGuiID left = ImGui::DockBuilderSplitNode(center, ImGuiDir_Left, 0.26f, nullptr, &center);
            const ImGuiID bottom = ImGui::DockBuilderSplitNode(center, ImGuiDir_Down, 0.3f, nullptr, &center);
            const ImGuiID inspector = ImGui::DockBuilderSplitNode(left, ImGuiDir_Down, 0.6f, nullptr, &left);
            ImGui::DockBuilderDockWindow("World", left);
            ImGui::DockBuilderDockWindow("Entity", inspector);
            ImGui::DockBuilderDockWindow("Services", inspector);
            ImGui::DockBuilderDockWindow("Asset Browser", bottom);
            ImGui::DockBuilderDockWindow("Console", bottom);
            ImGui::DockBuilderDockWindow("Main Viewport", center);
            ImGui::DockBuilderFinish(dock);
        }

        DrawWorldWindow();
        DrawEntityWindow();
        DrawServicesWindow();
        if (ImGui::Begin("Asset Browser"))
        {
            if (const auto world = m_assets.Draw(Rtti::GetTypeID<Framework::EntityWorldAsset>()); world.IsValid())
                OpenWorld(world);
        }

        ImGui::End();
        DrawViewport();
        DrawOpenWorld();
        DrawHistoryWindow();
        if (m_consoleVisible)
            m_console->Draw("Console", &m_consoleVisible);

        if (m_renderingVisible)
            m_rendering.Draw(&m_renderingVisible);

        DrawGameEditorWindows();
        EndInspectorInteraction();

        const bool popup = ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId);
        if (popup)
        {
            m_viewportHovered = false;
            m_viewportFocused = false;
        }

        UpdateKeyBindings();

        m_imgui->SetInputPassthrough(m_viewportHovered, m_viewportHovered && m_viewportFocused);
    }


    void Application::BuildRenderRequest(Graphics::RenderRequest& request)
    {
        request.AddViewport(GetMainViewport());
        if (auto* view = GetEditorView(); view && m_viewportTexture)
            request.AddView(view, m_viewportTexture.Get(), m_viewportCapture.TakeReadbackRequest());

        AddImGuiViews(request);
    }
} // namespace FE::Editor
