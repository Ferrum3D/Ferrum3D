#pragma once
#include <Shaders/Base/Base.h>

FE_HOST_BEGIN_NAMESPACE(FE::Graphics)
    //! Feedback tiles of textures that cannot be partially resident; partially resident ones use their sparse tile shape.
    FE_CONSTEXPR uint32_t kTextureFeedbackTileShift = 8;
    FE_CONSTEXPR uint32_t kTextureFeedbackTileSize = 1u << kTextureFeedbackTileShift;

    //! Feedback records one pixel of each square block of this many pixels per frame, a different one every frame.
    FE_CONSTEXPR uint32_t kTextureFeedbackBlockSize = 4;
    FE_CONSTEXPR uint32_t kTextureFeedbackPhaseCount = kTextureFeedbackBlockSize * kTextureFeedbackBlockSize;

    //! Residency rows are indexed by persistent texture descriptor index.
    FE_CONSTEXPR uint32_t kTextureResidencyRowCount = 32 * 1024;

    //! Where shaders find the resident mips of a texture. It fits one 16-byte load.
    struct TextureResidencyLayout final
    {
        //! First row of the residency map, or kInvalidIndex when the texture is not partially resident.
        uint32_t m_map;

        //! Width and height of the region grid in the low and high 16 bits; regions are the tiles of mip 0.
        uint32_t m_grid;

        //! Texture size in regions, so that frac(uv) * m_regionScale is the region coordinate.
        float2 m_regionScale;
    };

    struct ClearTextureFeedbackConstants final
    {
        RWStructuredBufferDescriptor<uint32_t> m_output;
        uint32_t m_wordCount;
        FE_RTTI_Reflect("D53E475C-111B-4A68-93D1-18F8F6BFA1CE");
    };
FE_HOST_END_NAMESPACE
