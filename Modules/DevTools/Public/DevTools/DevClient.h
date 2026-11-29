#pragma once
#include <DevTools/Console.h>
#include <DevTools/ScriptHost.h>

namespace FE::Commands
{
    //! @brief Development layer of a game client: a command host for the running world, scripts and a console overlay.
    //!
    //! The ` key shows and hides the console. Only commands flagged kRuntime are available, because the game runs its own
    //! systems on the world while the editor's edits assume a paused one.
    struct DevClientExtension final : public GameFramework::ApplicationExtension
    {
        explicit DevClientExtension(const ScriptHostDesc& desc = {});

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
        bool m_isConsoleVisible = false;
    };
} // namespace FE::Commands
