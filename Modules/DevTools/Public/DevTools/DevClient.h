#pragma once
#include <DevTools/Console.h>
#include <DevTools/McpServer.h>
#include <DevTools/RenderingWindow.h>
#include <DevTools/ScriptHost.h>

namespace FE::Commands
{
    //! @brief Development layer of a game client: a command host for the running world, scripts, a console overlay, the
    //! Rendering window and optionally an MCP server for AI agents.
    //!
    //! The backtick key shows and hides the console and F2 the Rendering window. Only commands flagged kRuntime are available,
    //! because the game runs its own systems on the world while the editor's edits assume a paused one.
    struct DevClientExtension final : public GameFramework::ApplicationExtension
    {
        explicit DevClientExtension(const ScriptHostDesc& desc = {});

        //! @brief Serve the Model Context Protocol over the client's scripts; false with a message if the server cannot start.
        //!
        //! The server has no screenshot tool, because the game renders straight into its window.
        bool StartMcp(const McpServerDesc& desc, festd::string& error);

        void OnWorldLoaded(Framework::EntityWorld& world) override;
        void OnWorldUnloading(Framework::EntityWorld& world) override;
        void BeforeWorldUpdate(Framework::EntityWorld& world) override;
        void DrawImGui() override;

        [[nodiscard]] ScriptHost& GetScripts()
        {
            return m_scripts;
        }

    private:
        static ScriptHostDesc MakeDesc(ScriptHostDesc desc);

        CommandHost m_commands;
        CommandHostExtension m_commandExtension{ m_commands };
        ScriptHost m_scripts;
        ConsoleSink m_sink;
        ConsoleWindow m_console{ m_sink, m_scripts };
        RenderingWindow m_rendering{ m_commands };
        festd::unique_ptr<McpServer> m_mcp;
        bool m_isConsoleVisible = false;
        bool m_isRenderingVisible = false;
    };
} // namespace FE::Commands
