#pragma once
#include <DevTools/McpServer.h>
#include <Graphics/Core/Readback.h>

namespace FE::Editor
{
    //! @brief Captures the editor viewport as PNG images for the MCP screenshot tool.
    struct ViewportCapture final : public Commands::McpHost
    {
        bool BeginScreenshot(uint32_t maxSize, festd::string& error) override;
        Commands::AsyncStatus PollScreenshot(festd::vector<std::byte>& png, festd::string& error) override;

        //! @brief The readback for the viewport rendered this frame, or null when no capture waits for one.
        [[nodiscard]] Graphics::Core::TextureReadback* TakeReadbackRequest();

        //! @brief Cancel a capture and release the readback buffer; call after rendering joined, before graphics shutdown.
        void Release();

    private:
        Graphics::Core::TextureReadback m_readback;
        uint32_t m_maxSize = 0;
        uint32_t m_waitedFrames = 0;
        bool m_isRequested = false;
        bool m_isScheduled = false;
    };


    //! @brief Encode 8-bit RGBA or BGRA texels as a PNG, scaled down to fit maxSize pixels on either side.
    bool EncodePng(festd::span<const std::byte> texels, Vector2UInt size, Graphics::Core::Format format, uint32_t maxSize,
                   festd::vector<std::byte>& png, festd::string& error);
} // namespace FE::Editor
