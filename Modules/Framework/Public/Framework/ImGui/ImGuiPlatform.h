#pragma once
#include <Core/IO/Path.h>
#include <Framework/Application/Core/PlatformApplication.h>
#include <Framework/Application/Core/PlatformWindow.h>
#include <festd/vector.h>

struct ImGuiContext;
struct ImGuiViewport;
enum ImGuiKey : int;

namespace FE::Framework
{
    //! @brief Dear ImGui context and platform backend implemented on PlatformApplication and PlatformWindow.
    //!
    //! It feeds platform events and window state to ImGui and owns the platform windows of secondary viewports.
    //! A renderer backend must be installed before the first frame and destroyed before this object.
    struct ImGuiPlatform final
    {
        ImGuiPlatform(Core::PlatformApplication* application, Core::PlatformWindow* mainWindow);
        ~ImGuiPlatform();

        ImGuiPlatform(const ImGuiPlatform&) = delete;
        ImGuiPlatform& operator=(const ImGuiPlatform&) = delete;

        //! @brief Translate events of the latest PlatformApplication::PollEvents and begin an ImGui frame.
        void NewFrame();

        //! @brief Render the ImGui frame, then create, update and destroy the platform windows of its viewports.
        void EndFrame();

        //! @brief Let an embedded game/editor viewport receive the engine's platform input.
        void SetInputPassthrough(bool mouse, bool keyboard)
        {
            m_mousePassthrough = mouse;
            m_keyboardPassthrough = keyboard;
        }

    private:
        struct ViewportData;

        //! Platform window of a destroyed viewport, hidden until ImGuiRenderer has destroyed its swapchain.
        struct RetiredWindow final
        {
            Rc<Core::PlatformWindow> m_window;
            int32_t m_frame = 0;
        };

        static ImGuiPlatform& Get();
        static Core::PlatformWindow* GetWindow(ImGuiViewport* viewport);

        static void CreateViewportWindow(ImGuiViewport* viewport);
        static void DestroyViewportWindow(ImGuiViewport* viewport);
        static void ShowViewportWindow(ImGuiViewport* viewport);
        static void UpdateViewportWindow(ImGuiViewport* viewport);

        void ProcessEvents();
        void ReleaseRetiredWindows();
        void UpdateModifier(ImGuiKey key, bool isDown);
        void UpdateMonitors();
        void UpdateCursor();

        Core::PlatformApplication* m_application = nullptr;
        Rc<Core::PlatformWindow> m_mainWindow;
        ImGuiContext* m_context = nullptr;
        //! Window layout of the UI, next to the executable; ImGui reads the file name for as long as the context exists.
        IO::Path m_settingsFile;
        festd::vector<RetiredWindow> m_retiredWindows;
        uint64_t m_previousFrameTicks = 0;
        //! Held left and right modifier keys, which ImGui reports as one modifier.
        uint32_t m_heldModifierSides = 0;
        bool m_areMonitorsDirty = true;
        bool m_mousePassthrough = false;
        bool m_keyboardPassthrough = false;
    };
} // namespace FE::Framework
