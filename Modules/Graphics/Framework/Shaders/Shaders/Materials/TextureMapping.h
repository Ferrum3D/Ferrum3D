#pragma once
#include <Shaders/Base/Base.h>

FE_HOST_BEGIN_NAMESPACE(FE::Graphics)
    //! Texture coordinate sets in the mesh vertex format.
    FE_CONSTEXPR uint32_t kMeshUvSetCount = 1;

    //! How a material computes the coordinates of a texture, packed into a material texture row so that texture feedback
    //! can reconstruct them without running the material.
    FE_CONSTEXPR uint32_t kTextureMappingProjectionMask = 0x3;
    FE_CONSTEXPR uint32_t kTextureMappingTexcoord = 0;
    FE_CONSTEXPR uint32_t kTextureMappingTriplanar = 1;

    //! Feedback cannot reconstruct the coordinates, so the texture records none.
    FE_CONSTEXPR uint32_t kTextureMappingUnsupported = 3;

    FE_CONSTEXPR uint32_t kTextureMappingUvSetShift = 2;
    FE_CONSTEXPR uint32_t kTextureMappingUvSetMask = 0x3;

    //! The coordinates are transformed as uv * xy + zw by a parameter at the packed byte offset.
    FE_CONSTEXPR uint32_t kTextureMappingTransformFlag = 1u << 4;

    //! The transform is an instance parameter; otherwise it is a material parameter.
    FE_CONSTEXPR uint32_t kTextureMappingInstanceTransformFlag = 1u << 5;

    //! The transform parameter has zw; a two-component one only scales.
    FE_CONSTEXPR uint32_t kTextureMappingTransformOffsetFlag = 1u << 6;

    FE_CONSTEXPR uint32_t kTextureMappingTransformByteOffsetShift = 16;
    FE_CONSTEXPR uint32_t kTextureMappingMaxTransformByteOffset = 0xffff;
FE_HOST_END_NAMESPACE
