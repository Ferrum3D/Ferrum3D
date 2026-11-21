--!strict

local Material = require("@engine/material")
local Pipeline = require("@engine/pipeline")

-- BaseColor carries the coverage mask in alpha. The visibility and shadow techniques use the material's own pixel shaders,
-- which discard uncovered pixels; MATERIAL_ATTRIBUTES makes the shared mesh shaders pass them the UV and material row.
local material = Material.new("AlphaTestedPBR")
local twoSided = material:specBool("TwoSided", true)

material:parameter("BaseColor", "Texture2D", "Material")
material:parameter("AlphaCutoff", "Scalar", "Material", { 0.5 })
material:parameter("Normal", "Texture2D", "Material")
material:parameter("Roughness", "Texture2D", "Material")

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
    t.shaderDefines["MATERIAL_ATTRIBUTES"] = "1"
    t.meshShader = "Shaders/Passes/Visibility/DepthVisibility.ms.hlsl"
    t.depthStencil = Pipeline.DepthStencilState.writeIfGreater()
    t.pixelShader = "Shaders/Materials/AlphaTestedPBRVisibility.ps.hlsl"
    return true
end)

material:technique("ShadowDepth", function(t, ctx)
    t.shaderDefines["MATERIAL_ATTRIBUTES"] = "1"
    t.shaderDefines["SHADOW_TWO_SIDED"] = ctx:getBool(twoSided) and "1" or "0"
    t.meshShader = "Shaders/Shadows/ShadowDepth.ms.hlsl"
    t.pixelShader = "Shaders/Materials/AlphaTestedPBRShadowDepth.ps.hlsl"
    return true
end)

material:technique("SurfaceEvaluate", function(t, ctx)
    t.computeShader = "Shaders/Materials/EvaluateAlphaTestedPBR.cs.hlsl"
    return true
end)

material:technique("DeferredShade", function(t, ctx)
    t.computeShader = "Shaders/Materials/ShadeStandardPBR.cs.hlsl"
    return true
end)

return material
