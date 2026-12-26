# Renderer

`Modules/Graphics/Framework` (`FeGraphics`) draws scenes. It knows nothing about entities; GameFramework fills the scene from
components, see [Graphics components](../game-framework/graphics.md).

| Term | Meaning |
|---|---|
| `Graphics::Renderer` | Renders frames and owns shared GPU resources |
| `Graphics::Scene` | What can be drawn: meshes, lights, volumes |
| `Graphics::View` | One camera's rendering of a scene, with its own modules |
| Module | A feature that is attached to the renderer, a scene or a view |
| `Graphics::RenderRequest` | Which views render into which viewports or textures this frame |

## Frame structure

`Renderer::RenderAsync` queues a frame on a job. Two functions synchronize with it:

- `WaitForScene` returns when the frame no longer reads scene and asset state. Call it before you change either.
- `WaitForRender` returns when all CPU work for the frame is done. Call it before you change viewports or shut down.

Every pass is recorded in one [frame graph](core.md#frame-graph) and one submission presents all viewports.

## View modules

Rendering features are view modules, derived from `Graphics::ViewModuleBase`:

1. `PrepareView` can change the render resolution and jitter the camera. FSR3 uses it.
2. `Update` publishes the module's data to the blackboard of the view.
3. The renderer calls the pass functions of all features in a fixed order. A function whose data is missing from the
   blackboard returns without adding a pass.

So a view has exactly the features whose modules it contains, and modules communicate only through the blackboard.

## Order of passes

| Step | Output |
|---|---|
| Visibility, with two-phase culling | Primitive IDs and depth, see [GPU-driven meshes](gpu-driven-rendering.md) |
| Texture feedback | Requests for texture streaming |
| Depth pyramid | Farthest and closest depth |
| Shadows | Shadow pages for the sun and local lights |
| Surface evaluation | Surface attributes from materials |
| Screen space shadow | Fine shadows of the sun |
| Deferred shading | Lit color |
| Forward transparency | Transparent surfaces over the lit color |
| Post processing before upscaling | Exposure metering, editor outlines |
| FSR3 | Color at output resolution |
| Post processing after upscaling | Effects at output resolution |
| Tonemapping, debug drawing, ImGui | The viewport image |

A debug mode replaces the lit color; passes that it makes unnecessary are skipped.

Color is scene-linear, multiplied by the exposure of the view (pre-exposed), and stored as `B10G11R11_UFLOAT`. Depth is a
reversed 32-bit float.

## Adding a feature

1. Create a view module that publishes the settings of the feature in `Update`.
2. Write a function that reads the blackboard and adds passes.
3. Call it at the right place in `RendererImpl`.
4. Add the module to camera views in `WorldGraphicsSceneService::CreateCameraView`.

Effects on the finished color don't need a change to the renderer: derive from the post-process module base in
`Graphics/Features/PostProcess/PostProcess.h`. These run in the order of the camera's profile and volumes can blend their
settings.

## Child views

A feature can render the scene from another camera inside a view, e.g. for a reflection. Call `Renderer::AddViewPasses`
from the setup of the parent view and read the results from the returned blackboard. The passes are recorded before
those that the parent adds afterwards.

## GPU database

Persistent scene data, such as instances, mesh groups, materials and lights, is stored in GPU tables. Their schemas are
`.gpudb` files in `Modules/Graphics/Framework/Gpudb`. [Codegen](../codegen.md) generates the C++ and HLSL code to access them.

The CPU writes rows and only changed pages are uploaded. A row ID stays valid until it is freed. IDs are reused, so clear
pending work for a row before you free it.

## Debug drawing

`Graphics::DebugDraw` draws lines and meshes for diagnostics in development builds. Prefer it to a temporary pass.
