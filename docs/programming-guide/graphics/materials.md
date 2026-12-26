# Materials and shaders

## Materials

A material is a Luau script, `<Name>.mat.luau`, which the asset builder runs. It declares parameters, textures,
specializations and techniques, and returns the material:

```lua
--!strict
local Material = require("@engine/material")
local Pipeline = require("@engine/pipeline")

local material = Material.new("TexturedPBR")
local twoSided = material:specBool("TwoSided", false)

material:parameter("Tint", "Vector", "Material", { 1, 1, 1, 1 })
material:parameter("UvScale", "Vector", "Instance", { 1, 1, 0, 0 })
material:texture("Albedo", "Material", { uvTransform = "UvScale" })

material:technique("SurfaceEvaluate", function(t, ctx)
    t.computeShader = "Shaders/Materials/EvaluateTexturedPBR.cs.hlsl"
    return true
end)

return material
```

A *material instance* is an asset that refers to a material and sets values for its parameters and specializations.

- **Parameters** can change at runtime without compiling anything.
- **Specializations** select a variant. Each combination in use compiles its own shaders, so add them sparingly.
- **Textures** name the parameter that transforms their coordinates, because texture streaming needs to reconstruct
  them.

The modules behind `@engine` are the material library, `Modules/Graphics/Framework/Assets/MaterialLibrary`. It is an asset
too, so build it before materials that use it.

## Techniques

A technique says how the material takes part in one kind of pass. Its function configures shaders and pipeline state, and
returns false if the variant doesn't support it.

| Role | Kind | Purpose |
|---|---|---|
| `DepthVisibility` | Graphics | Writes primitive IDs and depth |
| `ShadowDepth` | Graphics | Writes shadow pages |
| `SurfaceEvaluate` | Compute | Computes surface attributes from primitive IDs |
| `DeferredShade` | Compute | Lights the surface |
| `ForwardTransparency` | Graphics | Draws a transparent surface |
| `ShadowPageMark` | Graphics | Requests the shadow pages that a transparent surface samples |

An opaque material needs the first four, a transparent one the last two. Start from a material in
`Samples/GameSample/Assets/source`.

### Alpha testing

`AlphaTestedPBR.mat.luau` shows how to cut out surfaces such as leaves. Its visibility and shadow techniques set the define
`MATERIAL_ATTRIBUTES=1`, which passes texture coordinates and the material to the pixel shader, and use pixel shaders that discard
fragments.

Build the mask texture with mip levels that preserve the coverage at the same cutoff. Otherwise distant surfaces get thinner.

## Sharing structures with shaders

Headers next to the shaders are compiled as both C++ and HLSL. They declare the constants of a pass once:

```cpp
#pragma once
#include <Shaders/Base/Base.h>

FE_HOST_BEGIN_NAMESPACE(FE::Graphics::MyPass)

    struct Constants
    {
        float2 m_uvScale;
        Texture2DDescriptor<float4> m_input;
        SamplerDescriptor m_sampler;

        FE_RTTI_Reflect("<UUID>");
    };

FE_HOST_END_NAMESPACE
```

- Reflect them and run [codegen](../codegen.md); the frame graph finds descriptors through reflection.
- Check the layout. HLSL and C++ must agree on alignment, so add explicit padding.
- Use `FE_HOST` for parts that only C++ should see.
- HLSL supports only `typename` in templates, unlike the convention for C++.

## Where shaders come from

Shaders are compiled at runtime and identified by virtual paths, such as `Shaders/Materials/Mine.cs.hlsl`.

| Build | Source |
|---|---|
| Development | The source tree. Modules register their directory with `Graphics::Core::AddShaderSourceDirectory`, relative to `Env::GetEngineRoot`; a project sets `m_shaderDirectory` in `project.json`. |
| Shipping, or `--shader-packages` | Shader packages in the catalog. Modules register them with `Graphics::Core::AddShaderPackage`. |

A new module with shaders must do both and provide a `Shaders.asset` that builds the package.

Compiled shaders and the pipeline cache are stored in `ShaderCache/` next to the executable. Deleting it only costs a recompile.
Development builds also record every compiled permutation in the catalog; `ferrum build-shader-cache` compiles them ahead of
time for shipping.

## Hot reload

When you save a shader or a header it includes, the running game or editor recompiles the affected shaders and swaps their
pipelines at the end of a frame. If there is an error, it is logged and the old pipelines stay.

Use `--optimized-shaders` for measurements in debug builds, which otherwise compile without optimization.
