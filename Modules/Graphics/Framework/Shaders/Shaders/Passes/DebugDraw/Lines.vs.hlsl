#include <Shaders/Passes/DebugDraw/Lines.hlsli>

//! Move the point behind the near plane along the segment until it lies on it; reverse-Z puts the plane at z == w.
float4 ClipToNearPlane(const float4 position, const float4 other)
{
    const float planeDistance = position.w - position.z;
    if (planeDistance >= 0.0f)
        return position;

    const float otherDistance = other.w - other.z;
    return lerp(position, other, planeDistance / (planeDistance - otherDistance));
}


PixelAttributes main(const uint32_t vertexID : SV_VertexID)
{
    const Line segment = GConstants.m_lines.Get()[vertexID / kLineVertexCount];
    const PassData pass = GConstants.m_pass.Load();

    // Two triangles: corner 0..5 maps to the segment end (t) and the side of the line.
    const uint32_t corner = vertexID % kLineVertexCount;
    const float t = (corner == 1 || corner == 2 || corner == 4) ? 1.0f : 0.0f;
    const float side = (corner == 2 || corner == 4 || corner == 5) ? 1.0f : -1.0f;

    const float4 clipStart = mul(float4(segment.m_start, 1.0f), pass.m_viewProjection);
    const float4 clipEnd = mul(float4(segment.m_end, 1.0f), pass.m_viewProjection);

    PixelAttributes attributes;
    attributes.m_color = UnpackColor(segment.m_color);
    attributes.m_halfWidth = (segment.m_widthAndOccludedOpacity & 0xffff) / 32.0f;
    attributes.m_occludedOpacity = (segment.m_widthAndOccludedOpacity >> 16) / 65535.0f;

    // Segments entirely behind the camera collapse to a point outside the clip volume.
    if (clipStart.w - clipStart.z < 0.0f && clipEnd.w - clipEnd.z < 0.0f)
    {
        attributes.m_position = float4(0.0f, 0.0f, -1.0f, 1.0f);
        attributes.m_edgeDistance = 0.0f;
        return attributes;
    }

    const float4 start = ClipToNearPlane(clipStart, clipEnd);
    const float4 end = ClipToNearPlane(clipEnd, clipStart);

    // Expand in output pixels, one pixel further than the width for the antialiased edge.
    const float2 halfSize = pass.m_outputSize * 0.5f;
    const float2 screenStart = start.xy / start.w * halfSize;
    const float2 screenEnd = end.xy / end.w * halfSize;
    const float2 delta = screenEnd - screenStart;
    const float2 direction = dot(delta, delta) > 1e-8f ? normalize(delta) : float2(1.0f, 0.0f);
    const float2 normal = float2(-direction.y, direction.x);
    const float extent = attributes.m_halfWidth + 1.0f;
    const float2 offset = normal * side * extent + direction * (t * 2.0f - 1.0f) * extent;

    const float4 position = lerp(start, end, t);
    attributes.m_position = float4(position.xy + offset / halfSize * position.w, position.zw);
    attributes.m_edgeDistance = side * extent;
    return attributes;
}
