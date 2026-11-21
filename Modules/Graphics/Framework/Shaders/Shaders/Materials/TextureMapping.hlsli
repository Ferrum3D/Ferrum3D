#pragma once
#include <Shaders/Materials/TextureMapping.h>

//! Coordinate conventions shared by material shaders and texture feedback. Materials that declare a texture mapping must
//! compute their coordinates with these functions, so that feedback requests the tiles they sample.
namespace TextureMapping
{
    float2 Transform(const float2 uv, const float4 transform)
    {
        return uv * transform.xy + transform.zw;
    }


    //! Scales texture coordinate gradients by the transform; the offset does not change them.
    float2 TransformGradient(const float2 gradient, const float4 transform)
    {
        return gradient * transform.xy;
    }


    //! World-space coordinates of a triplanar plane: plane 0 projects along X, 1 along Y and 2 along Z.
    float2 GetTriplanarCoordinates(const float3 position, const uint plane)
    {
        if (plane == 0)
            return position.zy;

        if (plane == 1)
            return position.xz;

        return position.xy;
    }
} // namespace TextureMapping
