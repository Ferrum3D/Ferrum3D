# Renderer sample

Visibility rasterization, GBuffer evaluation and deferred compute shading are the default pipeline. Each stage has its own view module and exchanges targets through the FrameGraph blackboard. The forward path has been removed. See [Stage 5 notes](../../VISIBILITY_BUFFER_STAGE5.md).

FSR3 upscaling is enabled through `Fsr3::ViewModule`, using the vendored shaders and engine render graph without the
FidelityFX host API. Its default `m_renderScale` is `2.0f / 3.0f` (Quality); `1.0f` enables Native AA. Deactivate the module
to restore native rendering without temporal upscaling. Call `ResetHistory()` on camera cuts. Resizing
and skipped views reset history automatically. The module adjusts the view through `ViewModuleBase::PrepareView`: scene
rendering is jittered, and the GBuffer motion target it requests uses unjittered current and previous camera matrices and
previous mesh-instance transforms. Views without such a module produce no motion target. Tonemapping and UI read
`RendererViewData::m_outputColorTarget` at the output resolution.
Exposure and pre-exposure are shared in `Shaders/Shading/Exposure.h`. Frame generation is not integrated.

Validation is disabled by default. Add `--api-validation` for Vulkan API checks, or `--gpu-validation` for GPU-assisted checks (which also enables API validation). Use neither flag for performance measurements and Nsight captures.

Stage 3 adds `evaluation-tile`, `evaluation-group`, `surface-color`, `surface-normal`, `surface-properties`, `surface-emissive`, and `surface-route` modes to `--visibility-debug`. These show GPU classification and surface evaluation. See [Stage 3 notes](../../VISIBILITY_BUFFER_STAGE3.md).

Use `--visibility-debug <mode>` for Stage 2 diagnostics (`visibility`, `instance`, `meshlet`, `triangle`, `uv`, `normal`, `tangent`, `derivatives`, `depth-error`). `--smoke` renders eight frames and exits. See [Stage 2 notes](../../VISIBILITY_BUFFER_STAGE2.md).

Build `RendererSample` and run it with `--project Samples/Renderer/project.json`, which names the sample and its `Assets`
catalog; Visual Studio passes the option when debugging, and without it the sample loads `project.json` next to the executable.
Development builds read shader sources from the engine source tree; without it, shaders come from the packages in the
catalog.
The sample displays warm bunnies on the left, textured bunnies and a damaged helmet in the center, and cool bunnies on the right,
using the visibility and deferred passes. Every object rotates around its local Y axis at 30 degrees per second,
with frame delta time measured by the engine high-resolution timer.

GPU validation, lifecycle stress modes, and benchmarks live in `Samples/GpuDrivenTestApp`.
Each application has its own asset depot. Renderer uses `StanfordBunny`, `Textured`, `texture`, `BunnyMaterial`, `BunnyVariants`, `BunnyWarm`, and `BunnyCool`.
Rebuild these with FerrumCli using `Samples/Renderer/Assets/source` as the source root and `Samples/Renderer/Assets` as the output root.

The helmet uses explicit StandardPBR material and base-color, ORM, BC5 normal, and emissive DDS texture assets.
Both meshes request LOD 0 for full detail. Mesh requests use finest-first indices, like texture mip requests;
the streamer converts them to the internal coarsest-first storage order.
After initial asset loading, requested mesh LODs and texture mips stream in the background while the sample renders.
Base color and emissive are sampled through sRGB formats; ORM and normals remain linear.
The source normal DDS uses the glTF/MikkTSpace +Y convention and is imported without conversion.
The PBR shader uses GGX, height-correlated Smith visibility, Schlick Fresnel, and energy-conserving Lambert diffuse.
`GlobalLightingSceneModule` supplies a directional light with 10,000 lux perpendicular illuminance before atmospheric attenuation,
and a spherical Rayleigh/Mie/ozone sky atmosphere. The sample configures this module explicitly; GameSample authors the same
settings in its world asset. Emissive texels modulate 1,000 cd/m^2, and per-view histogram exposure supplies pre-exposure before writing HDR.
The sky and light disc fill background pixels in HDR before tonemapping. There is no IBL; AO is reserved for future indirect lighting.
The final pass uses the Narkowicz ACES filmic fit followed by the sRGB transfer function into a UNORM swapchain
with the sRGB nonlinear presentation color space.

After building FerrumCli, build these files in order using `ferrum build --asset <file>
--source-root Samples/Renderer/Assets/source --output Samples/Renderer/Assets`:
`Helmet/DamagedHelmet.asset`, `Helmet/StandardPBR.asset`, `Helmet/DamagedHelmet_a.asset`,
`Helmet/DamagedHelmet_orm.asset`, `Helmet/DamagedHelmet_n.asset`, `Helmet/DamagedHelmet_e.asset`,
and `Helmet/DamagedHelmetMaterial.asset` (all paths under `Samples/Renderer/Assets`). Model import generates missing tangents
with meshoptimizer's MikkTSpace-compatible mode and preserves tangent seams.
