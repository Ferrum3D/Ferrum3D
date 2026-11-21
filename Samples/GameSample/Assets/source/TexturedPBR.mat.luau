--!strict

local Material = require("@engine/material")
local Pipeline = require("@engine/pipeline")

local material = Material.new("TexturedPBR")
local twoSided = material:specBool("TwoSided", false)

material:parameter("Tint", "Vector", "Material", { 1, 1, 1, 1 })
material:parameter("UvScale", "Vector", "Instance", { 1, 1, 0, 0 })
material:texture("Albedo", "Material", { uvTransform = "UvScale" })
-- x: roughness; y: metallic.
material:parameter("Properties", "Vector", "Material", { 0.6, 0, 0, 0 })

local function setCull(t, ctx)
    t.rasterization = Pipeline.RasterizationState.fillBackCull()
    if ctx:getBool(twoSided) then
        t.rasterization.cullMode = "None"
    end
end

material:technique("DepthVisibility", function(t, ctx)
    t.renderTargetFormats = { "R32G32_UINT" }
    setCull(t, ctx)
    t.depthTargetFormat = "D32_SFLOAT"
    t.meshShader = "Shaders/Passes/Visibility/DepthVisibility.ms.hlsl"
    t.depthStencil = Pipeline.DepthStencilState.writeIfGreater()
    t.pixelShader = "Shaders/Passes/Visibility/DepthVisibility.ps.hlsl"
    return true
end)

-- Shadow pages are written by the pixel shader without render targets; the mesh shader culls primitives.
material:technique("ShadowDepth", function(t, ctx)
    t.shaderDefines["SHADOW_TWO_SIDED"] = ctx:getBool(twoSided) and "1" or "0"
    t.meshShader = "Shaders/Shadows/ShadowDepth.ms.hlsl"
    t.pixelShader = "Shaders/Shadows/ShadowDepth.ps.hlsl"
    return true
end)

material:technique("SurfaceEvaluate", function(t, ctx)
    t.computeShader = "Shaders/Materials/EvaluateTexturedPBR.cs.hlsl"
    return true
end)

material:technique("DeferredShade", function(t, ctx)
    t.computeShader = "Shaders/Materials/ShadeStandardPBR.cs.hlsl"
    return true
end)

return material
