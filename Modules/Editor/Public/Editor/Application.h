#pragma once
#include <Core/RTTI/Any.h>
#include <DevTools/CommandHost.h>
#include <DevTools/Console.h>
#include <DevTools/KeyBindings.h>
#include <DevTools/McpServer.h>
#include <DevTools/RenderingWindow.h>
#include <DevTools/ScriptHost.h>
#include <Editor/AssetBrowser.h>
#include <Editor/CameraMovementSystem.h>
#include <Editor/Gizmos.h>
#include <Editor/LightVisualizationSystem.h>
#include <Editor/SelectionSystem.h>
#include <Editor/ViewportCapture.h>
#include <GameFramework/Application.h>

namespace FE::Editor
{
    //! Reusable paused world editor. Game-specific tools belong in the game's shared library.
    //!
    //! Every edit of the world goes through the command host, which records it for undo and redo.
    struct Application : GameFramework::Application
    {
        FE_RTTI("7BE656B8-24BA-48FF-8F35-0AB778C3BCD2");

        bool Initialize(const GameFramework::ApplicationSettings& settings) override;

        //! @brief Primary selected entity, or an invalid ID.
        [[nodiscard]] Framework::EntityID GetSelection();

        //! @brief Replace the selection with one entity, or clear it with an invalid ID; applies at the next safe point.
        void Select(Framework::EntityID entity);

        [[nodiscard]] Commands::CommandHost& GetCommands()
        {
            return m_commands;
        }

        //! @brief Development scripts; exists after Initialize. "@project" names the asset directory.
        [[nodiscard]] Commands::ScriptHost& GetScripts()
        {
            return *m_scripts;
        }

        //! @brief Contextual key bindings; exists after Initialize.
        //!
        //! Context tags are "global", "viewport", "hierarchy", "inspector", "console" and "popup"; facts are selection.any,
        //! selection.single, selection.count, viewport.focused, viewport.hovered, world.canSave and textInput.
        [[nodiscard]] Commands::KeyBindings& GetKeyBindings()
        {
            return *m_keyBindings;
        }

        //! @brief Serve the Model Context Protocol from Initialize on; the instance file that `ferrum mcp` reads goes to the
        //! directory and names the project file, which `ferrum mcp` matches.
        void EnableMcp(const IO::Path& instanceDirectory, const IO::Path& projectFile)
        {
            m_mcpDirectory = instanceDirectory;
            m_mcpProjectFile = projectFile;
        }

        //! @brief Run a script file once the first world is ready.
        //!
        //! With exitWhenDone the editor exits after the script, with code 0 when it finished and 1 when it failed.
        void SetStartupScript(festd::string_view path, bool exitWhenDone);

        //! Queue a visibility-buffer pick at normalized viewport coordinates.
        bool Pick(Vector2 position);

    protected:
        void PrepareWorldDefinition(Framework::EntityWorldAsset& definition) override;
        void OnWorldLoaded() override;
        void OnWorldUnloading() override;
        void BeforeWorldUpdate() override;
        void ScheduleWorldUpdate(Framework::EntityWorld& world) override;
        void DrawImGuiWindows() override;
        void BuildRenderRequest(Graphics::RenderRequest& request) override;
        virtual void DrawGameEditorMenu() {}
        virtual void DrawGameEditorWindows() {}

    private:
        //! Builds saved assets into the editor's asset directory with the asset pipeline.
        struct AssetPipelineService final : public Commands::AssetBuildService
        {
            IO::Path m_outputDirectory;

            bool BuildAsset(const IO::Path& assetFile) override;
        };

        Graphics::View* GetEditorView();
        void UpdateWindowTitle();
        [[nodiscard]] bool CanSave() const;
        void EnqueueGizmoEdit(bool isDragging);
        void EndInspectorInteraction();
        void UpdateStartupScript();
        void RegisterKeyBindings();
        void UpdateKeyBindings();
        [[nodiscard]] festd::string GetShortcut(festd::string_view run) const;
        void DrawEditMenu();
        void DrawWindowMenu();
        void DrawHistoryWindow();
        void DrawEntityHeader(Framework::Entity& entity);
        void DrawWorldWindow();
        void DrawEntityWindow();
        void DrawServicesWindow();
        void DrawComponent(Framework::Entity& entity, const Framework::EntityComponentInfo& component);
        void DrawEntity(Framework::Entity& entity, uint32_t depth);
        //! @brief Draw the bar of tools below the main menu; the dock space starts below it.
        void DrawToolbar();
        void DrawGizmoModeButtons();
        void DrawViewport();
        void DrawOpenWorld();

        Commands::CommandHost m_commands;
        Commands::CommandHostExtension m_commandExtension{ m_commands };
        Commands::RenderingWindow m_rendering{ m_commands };
        Commands::ConsoleSink m_consoleSink;
        festd::unique_ptr<Commands::ScriptHost> m_scripts;
        festd::unique_ptr<Commands::ConsoleWindow> m_console;
        festd::unique_ptr<Commands::KeyBindings> m_keyBindings;
        ViewportCapture m_viewportCapture;
        IO::Path m_mcpDirectory;
        IO::Path m_mcpProjectFile;
        festd::unique_ptr<Commands::McpServer> m_mcp;
        //! Key events of the last UI frame, dispatched at the next safe point.
        festd::inline_vector<Commands::KeyEvent, 16> m_pendingKeys;
        festd::string m_startupScript;
        Scripting::ScriptID m_startupScriptID;
        bool m_exitAfterStartupScript = false;
        AssetPipelineService m_assetPipeline;
        //! The opened world's definition as stored in its asset, before the editor added its systems and services.
        Framework::EntityWorldAsset m_sourceDefinition;
        festd::string m_worldName;
        festd::string m_windowTitle;
        Commands::InteractionID m_inspectorInteraction;
        Commands::InteractionID m_gizmoInteraction;
        AssetBrowser m_assets;
        TransformGizmo m_gizmo;
        IO::Path m_assetDirectory;
        //! ImGui reads the file name for as long as the context exists.
        IO::Path m_imguiSettingsFile;
        festd::string m_serviceSettingsError;
        Uuid m_cameraUuid = Uuid::kNull;
        Transform m_initialCamera = Transform::Translation(Vector3(0, 2, -6));
        Rc<Graphics::Core::Texture> m_viewportTexture;
        SelectionSystem m_selection;
        CameraMovementSystem m_cameraMovement;
        LightVisualizationSystem m_lightVisualization;
        Input::ContextHandle m_inputContext;
        bool m_editorSystemsRegistered = false;
        Vector2UInt m_viewportSize{ 1, 1 };
        bool m_viewportHovered = false;
        bool m_viewportFocused = false;
        bool m_openWorldDialog = false;
        bool m_openFailed = false;
        bool m_historyVisible = false;
        bool m_consoleVisible = true;
        bool m_renderingVisible = false;
        bool m_worldFocused = false;
        bool m_entityFocused = false;
        char m_worldPath[1024]{};
        char m_entityName[256]{};
        Uuid m_entityNameOwner = Uuid::kNull;
    };
} // namespace FE::Editor
