#pragma once
#include <Framework/Entities/EntityWorld.h>

namespace FE::Graphics
{
    struct RenderRequest;
} // namespace FE::Graphics

namespace FE::GameFramework
{
    //! @brief Optional application layer, e.g. development tools; shipping applications attach none.
    //!
    //! Hooks run on the main thread after the application's own hook of the same stage, except OnWorldUnloading,
    //! which runs before it.
    struct ApplicationExtension
    {
        virtual ~ApplicationExtension() = default;

        virtual void OnWorldLoaded(Framework::EntityWorld&) {}
        virtual void OnWorldUnloading(Framework::EntityWorld&) {}

        //! @brief Main-thread safe point before the world update; the world is outside an update epoch.
        virtual void BeforeWorldUpdate(Framework::EntityWorld&) {}

        //! @brief Draw ImGui windows within the application's ImGui frame.
        virtual void DrawImGui() {}

        //! @brief Add views or viewports after the application built its render request.
        virtual void BuildRenderRequest(Graphics::RenderRequest&) {}
    };
} // namespace FE::GameFramework
