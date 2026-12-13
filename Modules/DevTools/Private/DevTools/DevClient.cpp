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


    bool DevClientExtension::StartMcp(const McpServerDesc& desc, festd::string& error)
    {
        FE_Assert(!m_mcp, "MCP is already served");

        McpServerDesc serverDesc = desc;
        serverDesc.m_log = &m_sink;
        m_mcp = festd::make_unique<McpServer>(m_scripts, serverDesc);
        if (m_mcp->Start(error))
            return true;

        m_mcp.reset();
        return false;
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
        if (m_mcp)
            m_mcp->BeforeWorldUpdate(world);
    }


    void DevClientExtension::DrawImGui()
    {
        // Typing into the console must not toggle it, so the keys only count while no text field has focus.
        const bool isTyping = ImGui::GetIO().WantTextInput;
        if (!isTyping && ImGui::IsKeyPressed(ImGuiKey_GraveAccent, false))
        {
            m_isConsoleVisible = !m_isConsoleVisible;
            if (m_isConsoleVisible)
                m_console.FocusInput();
        }

        if (!isTyping && ImGui::IsKeyPressed(ImGuiKey_F2, false))
            m_isRenderingVisible = !m_isRenderingVisible;

        if (m_isConsoleVisible)
            m_console.Draw("Console", &m_isConsoleVisible);

        if (m_isRenderingVisible)
            m_rendering.Draw(&m_isRenderingVisible);

        ImGuiViewport* viewport = ImGui::GetMainViewport();
        m_rendering.DrawFrozenFrustum(*ImGui::GetBackgroundDrawList(viewport), viewport->Pos, viewport->Size);
    }


    ScriptHostDesc DevClientExtension::MakeDesc(ScriptHostDesc desc)
    {
        desc.m_runtimeCommandsOnly = true;
        return desc;
    }
} // namespace FE::Commands
