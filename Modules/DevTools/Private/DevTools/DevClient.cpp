#include <Core/IO/Path.h>
#include <DevTools/DevClient.h>
#include <imgui.h>

namespace FE::Commands
{
    DevClientExtension::DevClientExtension(const ScriptHostDesc& desc)
        : m_scripts(m_commands, MakeDesc(desc))
    {
        m_console.SetHistoryFile(IO::Directory::GetExecutableDirectory() / "console-history.txt");
    }


    void DevClientExtension::OnWorldLoaded(Framework::EntityWorld& world)
    {
        m_commandExtension.OnWorldLoaded(world);
    }


    void DevClientExtension::OnWorldUnloading(Framework::EntityWorld& world)
    {
        m_scripts.OnWorldUnloading(world);
        m_commandExtension.OnWorldUnloading(world);
    }


    void DevClientExtension::BeforeWorldUpdate(Framework::EntityWorld& world)
    {
        m_commandExtension.BeforeWorldUpdate(world);
        m_scripts.BeforeWorldUpdate(world);
    }


    void DevClientExtension::DrawImGui()
    {
        // Typing into the console must not toggle it, so the key only counts while no text field has focus.
        if (!ImGui::GetIO().WantTextInput && ImGui::IsKeyPressed(ImGuiKey_GraveAccent, false))
        {
            m_isConsoleVisible = !m_isConsoleVisible;
            if (m_isConsoleVisible)
                m_console.FocusInput();
        }

        if (m_isConsoleVisible)
            m_console.Draw("Console", &m_isConsoleVisible);
    }


    ScriptHostDesc DevClientExtension::MakeDesc(ScriptHostDesc desc)
    {
        desc.m_runtimeCommandsOnly = true;
        return desc;
    }
} // namespace FE::Commands
