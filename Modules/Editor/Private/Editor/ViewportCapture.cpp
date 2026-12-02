#include <Core/Memory/Memory.h>
#include <Editor/ViewportCapture.h>

// stb allocates through the engine allocator. The file is excluded from unity builds, so the implementations stay here.
#define STBIW_MALLOC(size) FE::Memory::DefaultAllocate(size)
#define STBIW_REALLOC(pointer, size) FE::Memory::DefaultReallocate(pointer, size)
#define STBIW_FREE(pointer) ((pointer) ? FE::Memory::DefaultFree(pointer) : (void)0)
#define STBIR_MALLOC(size, context) ((void)(context), FE::Memory::DefaultAllocate(size))
#define STBIR_FREE(pointer, context) ((void)(context), (pointer) ? FE::Memory::DefaultFree(pointer) : (void)0)
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_RESIZE_STATIC
#define STB_IMAGE_RESIZE_IMPLEMENTATION
#pragma warning(push, 0)
#include <stb_image_resize.h>
#include <stb_image_write.h>
#pragma warning(pop)

namespace FE::Editor
{
    namespace
    {
        //! A capture fails when the viewport did not render or the GPU did not finish its copy within this many frames.
        constexpr uint32_t kMaxWaitedFrames = 600;


        void AppendBytes(void* context, void* data, const int size)
        {
            auto& png = *static_cast<festd::vector<std::byte>*>(context);
            const auto* bytes = static_cast<const std::byte*>(data);
            png.insert(png.end(), bytes, bytes + size);
        }
    } // namespace


    bool ViewportCapture::BeginScreenshot(const uint32_t maxSize, festd::string& error)
    {
        if (m_isRequested)
        {
            error = "a screenshot is already being captured";
            return false;
        }

        m_maxSize = maxSize;
        m_waitedFrames = 0;
        m_isRequested = true;
        m_isScheduled = false;
        return true;
    }


    Commands::AsyncStatus ViewportCapture::PollScreenshot(festd::vector<std::byte>& png, festd::string& error)
    {
        if (!m_isRequested)
        {
            error = "the screenshot was canceled";
            return Commands::AsyncStatus::kFailed;
        }

        festd::vector<std::byte> texels;
        Vector2UInt size;
        Graphics::Core::Format format;
        if (!m_isScheduled || !m_readback.TryGetLatest(texels, size, format))
        {
            if (++m_waitedFrames < kMaxWaitedFrames)
                return Commands::AsyncStatus::kPending;

            m_isRequested = false;
            error = "the viewport did not render";
            return Commands::AsyncStatus::kFailed;
        }

        m_isRequested = false;
        const bool isEncoded = EncodePng(texels, size, format, m_maxSize, png, error);
        return isEncoded ? Commands::AsyncStatus::kReady : Commands::AsyncStatus::kFailed;
    }


    Graphics::Core::TextureReadback* ViewportCapture::TakeReadbackRequest()
    {
        if (!m_isRequested || m_isScheduled || m_readback.HasPending())
            return nullptr;

        m_isScheduled = true;
        return &m_readback;
    }


    void ViewportCapture::Release()
    {
        m_isRequested = false;
        m_isScheduled = false;
        if (!m_readback.IsInFlight())
            m_readback.Reset();
    }


    bool EncodePng(const festd::span<const std::byte> texels, const Vector2UInt size, const Graphics::Core::Format format,
                   const uint32_t maxSize, festd::vector<std::byte>& png, festd::string& error)
    {
        using Graphics::Core::Format;

        const bool isRgba = format == Format::kR8G8B8A8_UNORM || format == Format::kR8G8B8A8_SRGB;
        const bool isBgra = format == Format::kB8G8R8A8_UNORM || format == Format::kB8G8R8A8_SRGB;
        if (!isRgba && !isBgra)
        {
            error = "screenshots support 8-bit RGBA and BGRA viewports";
            return false;
        }

        const uint32_t texelCount = size.x * size.y;
        if (texels.size() < texelCount * 4)
        {
            error = "the viewport copy is incomplete";
            return false;
        }

        // Viewport alpha is not coverage, so screenshots are opaque.
        festd::vector<uint8_t> rgba(texelCount * 4);
        for (uint32_t texel = 0; texel < texelCount; ++texel)
        {
            const auto* source = reinterpret_cast<const uint8_t*>(texels.data()) + texel * 4;
            uint8_t* target = rgba.data() + texel * 4;
            target[0] = isBgra ? source[2] : source[0];
            target[1] = source[1];
            target[2] = isBgra ? source[0] : source[2];
            target[3] = 255;
        }

        Vector2UInt outputSize = size;
        festd::vector<uint8_t> scaled;
        const uint32_t largest = Math::Max(size.x, size.y);
        if (largest > maxSize)
        {
            outputSize.x = Math::Max(1u, size.x * maxSize / largest);
            outputSize.y = Math::Max(1u, size.y * maxSize / largest);
            scaled.resize(outputSize.x * outputSize.y * 4);
            const int isResized = stbir_resize_uint8(rgba.data(),
                                                     static_cast<int>(size.x),
                                                     static_cast<int>(size.y),
                                                     0,
                                                     scaled.data(),
                                                     static_cast<int>(outputSize.x),
                                                     static_cast<int>(outputSize.y),
                                                     0,
                                                     4);
            if (!isResized)
            {
                error = "the viewport copy cannot be scaled";
                return false;
            }
        }

        const uint8_t* pixels = scaled.empty() ? rgba.data() : scaled.data();
        png.clear();
        const int isWritten = stbi_write_png_to_func(&AppendBytes,
                                                     &png,
                                                     static_cast<int>(outputSize.x),
                                                     static_cast<int>(outputSize.y),
                                                     4,
                                                     pixels,
                                                     static_cast<int>(outputSize.x * 4));
        if (!isWritten)
        {
            error = "the PNG cannot be written";
            return false;
        }

        return true;
    }
} // namespace FE::Editor
