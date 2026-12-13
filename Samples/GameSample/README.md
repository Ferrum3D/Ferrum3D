# GameSample

The sample is split into `GameSample_Lib` (the game, shared with the editor) and `main.cpp`, the entry point of the
`GameSample` target. `fe_add_game_project()` creates both in one call. The sample has no gameplay code of its own: its world
is authored data, and the game is a plain `GameFramework::Application`; a game registers its systems and services in the
application that `CreateGame` returns. The target builds the sample's own `ferrum.exe` into
`cmake-build/<preset>/GameSample/<config>`: `ferrum` runs the game, `ferrum editor` opens the editor, and development builds
also have the asset commands of the engine's `ferrum` (`build`, `serve`, `import`, ...). A project without editor code, such
as this one, gets the engine's `Editor::Application`; editor code goes in a library that `EDITOR_DIRECTORY` names.
`ferrum --help` and `ferrum run --help` list the commands and options.

`project.json` holds the project's name, its asset directory, `Assets`, relative to the file, and `m_world`, the world asset
that the game and the editor open first (`--world <UUID>` replaces it); the game and the editor use that catalog. A development `ferrum` loads the `project.json` that `--project` names, so the executable is run with
`--project Samples/GameSample/project.json`, which Visual Studio passes when debugging; a shipping build embeds it. The editor
is named after the project, with " Editor" appended.

Run `cmake-build/windows-debug-msvc/GameSample/Debug/ferrum.exe editor --project Samples/GameSample/project.json` for the
paused editor.
Its dock layout provides an World and Entity windows with RTTI component inspection and transform
controls, an asset grid, and a scene viewport. Double-click a world asset or use File > Open
(Ctrl+O) to load it. Click geometry to select, drag axis handles to translate, and hold RMB
with WASD/QE to fly the editor camera (Shift speeds up movement). The camera is transient
and the authored world remains paused without physics simulation.

`--frames N` exits after N frames once the world is ready, for scripted runs of the game or the editor.

The editor's "Console" window (Window > Console) and the game's console overlay (toggled with `` ` `` in development builds)
evaluate Luau, where every editor command is a function, e.g. `entity.create("Lamp")` or
`sel():set("Transform", "local.rotation", euler(0, 90, 0))`; see `Modules/DevTools/README.md`. `ferrum script run --file
<path>` opens the editor, runs a script once the world is ready and exits with 0 when it finished or 1 when it failed;
`@project/name` names `name.luau` in `Assets`. `ferrum script api --output <directory>` writes `ferrum.d.luau` for luau-lsp.

AI agents connect to the game or the editor through the Model Context Protocol. `ferrum --mcp` and `ferrum editor --mcp`
serve it, and `ferrum mcp` connects an MCP client on standard input and output to a running game or editor of the project
that `--project` names; `--launch` starts the editor when neither is running. For Claude Code:

```json
{ "mcpServers": { "ferrum": { "command": "<repository>/cmake-build/windows-debug-msvc/GameSample/Debug/ferrum.exe", "args": ["mcp", "--launch", "--project", "<repository>/Samples/GameSample/project.json"] } } }
```

Agents can list and execute commands, run Luau, query the world, read the log and the history and, in the editor, take
viewport screenshots; their edits are undoable steps of the history. A game offers only runtime commands, among them the
rendering commands below. Agents build assets by running `ferrum build` or `ferrum serve` beside the game or editor, which
reloads the artifacts that change.

Editor shortcuts are key bindings; `editor-keybindings.luau` next to `ferrum.exe` in `cmake-build/<preset>/GameSample/<config>`
adds, replaces or removes them, see "Key bindings" in `Modules/DevTools/README.md`.

Visibility rasterization, GBuffer evaluation and deferred compute shading are the default pipeline. Each stage has its own view module and exchanges targets through the FrameGraph blackboard. Transparent materials use a clustered forward pass after deferred lighting and before tonemapping. See [Stage 5 notes](../../VISIBILITY_BUFFER_STAGE5.md).

For repeatable GPU measurements, `--gpu-timings` logs the average and maximum time of every GPU profiler zone over windows of `--gpu-timing-frames N` frames (120 by default). `--optimized-shaders` compiles shaders with optimizations in debug builds, which otherwise use unoptimized shaders. `--window 1920x1080`, `--paused` and `--frames N` fix the window size and the world, and exit after N frames. The camera and the rendering settings are commands of the console, scripts and MCP rather than options: `camera.place({ transform = { translation = vec(0, 9, -22), rotation = euler(10, 0, 0) } })` places the first camera, and `rendering.set({ settings = { shadows = { rayCount = 4, raySampleCount = 8 } } })` changes only the settings it names. The shadow settings are the rays per pixel and the samples along each, the levels added beyond the output resolution when the view upscales (`upscaleLevelBias`) and the largest distance in meters around a receiver that its shadow rays cross (`maxKernelRadius`); the Rendering window exposes them too. `rendering.stats()` returns the culling, shadow, exposure and texture streaming statistics of the camera view.

Validation is disabled by default. Add `--ecs-validation` to check ECS schedules. Add `--api-validation` for Vulkan API checks, or `--gpu-validation` for GPU-assisted checks (which also enables API validation). Leave validation disabled for performance measurements and Nsight captures. The former `--no-api-validation` flag only hid validation messages and did not disable validation.

With `TRACY_ENABLE`, Tracy shows `Vulkan Graphics` and `Vulkan Async Copy` GPU contexts. Each queue has one GPU track, independent of the CPU worker recording its commands. FrameGraph scopes and passes retain their names; copy batches contain buffer-copy, buffer-upload and texture-upload zones. Transfer-only queues require timestamp support and host query resets. During continuous uploads, timing zones are skipped if the query pool fills and resume after completed submissions are collected, without blocking uploads.

Debug modes show the stages of the pipeline: `rendering.set({ settings = { debugMode = "<mode>" } })` or the Rendering window selects one for every camera view. Stage 2 modes are `visibility`, `instance`, `meshlet`, `triangle`, `uv`, `normal`, `tangent`, `derivatives` and `depth-error` (see [Stage 2 notes](../../VISIBILITY_BUFFER_STAGE2.md)); Stage 3 adds `evaluation-tile`, `evaluation-group`, `surface-color`, `surface-normal`, `surface-properties`, `surface-emissive` and `surface-route`, which show GPU classification and surface evaluation (see [Stage 3 notes](../../VISIBILITY_BUFFER_STAGE3.md)).

Camera views enable FSR3 upscaling at Quality (`Fsr3::ViewModule::m_renderScale = 2.0f / 3.0f`). Set the scale to `1.0f`
for Native AA, or deactivate the module for native rendering. Debug visualizations bypass upscaling. Transparent materials
write an additional `R8_UNORM` reactive render target with max blending; `Fsr3::Masks` accepts a separate optional
transparency/composition texture for effects that need it. The upscaler runs before tonemapping and UI, without frame generation.

Build the `GameSample` target. GameSample owns its asset catalog:

- `Assets/source/Helmet/`: model, textures, and material source files.
- `Assets/Helmet/`: the corresponding authored `.asset` definitions.
- `Assets/World.asset`: the source-less world definition with 50 dynamic rigid bodies in five layers, a static box floor and one camera.
- `Assets/source/`: bunny model, texture and material scripts.
- `Assets/*.asset`: bunny model, texture and three material variants.
- `Assets/Input/`: source-less movement, elevation, look actions and the world input mapping context.
- `Assets/artifacts/`: cooked data and metadata produced by FerrumCli, including the engine's shader packages and editor
  input assets and gizmo meshes, whose definitions live in `Modules/Graphics/Framework/Assets`, `Modules/GameFramework/Assets`
  and `Modules/Editor/Assets`.

The catalog is built from four depots: the sample's own and the three engine module depots. From the repository root:

```powershell
$cli = "cmake-build/windows-debug-msvc/GameSample/Debug/ferrum.exe"
$depots = "Samples/GameSample/Assets;Modules/GameFramework/Assets;Modules/Graphics/Framework/Assets;Modules/Editor/Assets"
& $cli build --all --depot $depots --output Samples/GameSample/Assets
& $cli --project Samples/GameSample/project.json
```

`build --all` finds every `.asset` file, builds definitions in dependency order and runs independent builds in parallel.
Products whose inputs did not change are skipped. While editing assets, run `& $cli serve --depot $depots --output
Samples/GameSample/Assets` instead: it rebuilds whatever a change affects, and a running game or editor reloads the new
artifacts. `& $cli status --output Samples/GameSample/Assets` prints the server's build status and errors. Build results
are kept in `Assets/.ferrum-build`, which is not committed; builds never modify `.asset` files.

New definitions are still created with `import`, e.g. `& $cli import --asset Samples/GameSample/Assets/source/Floor.gltf`
or `& $cli import --asset-type AB1B29E1-D167-43AA-8718-B3F8693FE184 --output Samples/GameSample/Assets/World.asset`.

CMake builds executables only. The sample loads exclusively from its own `Assets` directory. `World.asset` is a normal source-less serialized asset with reflected component values. To create a new world asset, use `ferrum import --asset-type AB1B29E1-D167-43AA-8718-B3F8693FE184 --output <PATH>` and edit its authored values; reimport preserves those values and refreshes nested asset dependencies.

The disk world contains 50 helmets and bunnies in five layers of ten (a 5 by 2 grid per layer, with nominal 3-meter horizontal and 2.6-meter vertical spacing, randomized by up to 0.3 meters horizontally and 0.08 meters vertically), each with TransformComponent, MeshComponent, and a dynamic PhysicsBodyComponent. All 50 use the shared Sphere.asset collision asset. A visible cube mesh with a static box collider forms the floor. The world registers WorldPhysicsService and PhysicsSystem; simulation runs at 60 Hz before transform propagation and graphics extraction. The camera retains authored movement controls.

Move with WASD or arrows, elevate with E/Q, and hold RMB while moving the mouse to rotate. Movement uses elapsed world time; mouse rotation uses pixel deltas. The world registers WorldTimeService before WorldInputService and CameraMovementSystem before transform propagation. Cameras sharing a mapping table use one stack resolution per frame. Change action links or key/mouse bindings in the authored assets and rebuild them to customize controls.

The shared application ticks assets, commits entity changes, evaluates transforms, extracts camera and mesh membership on the main thread, extracts mesh transforms in parallel, then renders outside entity scheduling after the world update completes. Mesh and camera components own scene membership through non-serialized runtime fields; world teardown removes membership before releasing residency. PhysicsSystem advances rigid bodies during fixed updates. PostProcessComponent supplies the camera stack; PostProcessVolumeComponent owns a scene box through its activation lifecycle.

GameSample only supplies its project file; `FerrumCli::Main` reads the launch options. World loading advances during normal frames; until a camera is ready, the renderer presents a cleared background.

Application opens a shared materialization budget once per rendered frame: 32 construction/loading entity steps and 32 entities admitted to initialization/activation. Large worlds therefore become ready across several frames. Repeated commits or fixed updates in that frame share the quota. Octree culling combines small subtrees into batches targeting 64 entries; the profiler zone text reports the number of ranges and entries in each batch.

Input contexts are authored in the input service descriptor in `World.asset`. Cameras reference movement, elevation, and look action assets; RMB look sensitivity is authored in the mouse-delta binding.

Global lighting is also authored in `World.asset`, in the `WorldGraphicsSceneService` configuration. Its directional light specifies the
orientation, linear RGB tint, reference daylight illuminance in lux and angular radius in radians; its sky atmosphere
specifies Hosek sky turbidity (1-10) and ground albedo. Local +Z of the light orientation points towards the light; world +Y
points up. At 120000 lux the model uses its physical daylight scale. Lower values proportionally dim both the directional light and sky.

The graphics service owns `GlobalLightingSceneModule`, which precomputes RGB sky coefficients and integrates the spectral
solar disc on the CPU when lighting settings change. The solar spectrum is converted through CIE XYZ to linear RGB; the
resulting attenuated sunlight is the illuminance of the directional light in PBR and simple lit materials. Background pixels evaluate the
[Hosek-Wilkie model](https://github.com/ebruneton/clear-sky-models/tree/master/atmosphere/model/hosek) and a uniform light disc.
Changing the displayed light radius preserves its integrated illuminance. The lower hemisphere uses Lambertian ground
radiance from CPU-integrated sky and sunlight. The directional light and sky switch off below the horizon; night skies, altitude-dependent
lighting, indirect skylight on geometry and aerial perspective are not implemented. Camera exposure uses a percentile-trimmed GPU histogram with asynchronous readback.
Manual EV100 and automatic adaptation are selectable in the Rendering window. Clear colors are black.

The editor's **Services** window lists registered world services and their captured configuration. Lighting settings, including
the nested atmosphere parameters, can be changed live even while paused; invalid values are rejected. Settings for services
without a runtime configuration API are read-only. Live edits last for the current world session; author persistent values in
the world asset and rebuild it with FerrumCli.

## Debug UI

The development game shows the engine's "Rendering" window with F2 and the editor under Window > Rendering
(`Commands::RenderingWindow`, see `Modules/DevTools/README.md`). Its "Culling" section toggles instance frustum and occlusion culling, meshlet frustum and occlusion culling, and LOD selection, sets the LOD error threshold in pixels, and freezes the culling camera. While frozen, all culling (frustum, LOD selection, instance and meshlet occlusion against the depth pyramid captured when the freeze started) uses the camera of that frame, and its frustum is drawn in yellow, so moving away shows exactly what that camera would render. "Culling statistics" shows the view's instances, meshlets and triangles tested, culled and rendered, and rendered instances per LOD. "Color meshes by LOD" (debug mode `lod`) colors meshes by their selected LOD, from green (most detailed) through yellow and red to blue. The window's edits are `rendering.set` commands, so `culling = { instanceOcclusionCulling = false }` in its settings does the same from a script or an agent.

The debug mode list is built from the modes published by the camera view's modules (`Visibility::DebugViewModule` for reconstruction modes, `GBufferDebug::ViewModule` for surface modes); the selection applies to every camera view. Docking and multi-viewports are enabled: dragging a window outside the main window gives it its own platform window and swapchain. Window layout persists in `imgui.ini` next to `ferrum.exe`; the editor uses `editor.ini`.

The editor's input assets are defined once in `Modules/GameFramework/Assets` and cooked into `Assets` by the depot build
above, so the game and the editor use the same catalog. Gameplay input assets remain under `Assets/Input`.

Shader sources come from the engine source tree that the executable was built from during development.
`--shader-packages` makes the sample read them only from the shader packages in its catalog, as a shipping build does.


## Local lights and transparency

`LocalLightingSceneModule` builds a view-local 32x32 pixel, 24 logarithmic depth-slice grid on the GPU. Conservative sphere/AABB
and cone/sphere tests produce dynamically sized light bitmasks, shared by deferred and forward PBR shading through `ComputeShading`. SimpleLit uses directional lighting only.
The shader scalarizes bitmask iteration across each wave. The grid covers the entire view frustum, including empty opaque
pixels, so transparent surfaces can look up lights at their own depth. It follows the cluster and flat-bitmask approaches in
Drobot's 2017 Improved Culling presentation and the Doom Eternal 2020 rendering presentation. Hybrid depth-refined tile
lists and hash scalarization from Doom Eternal are future optimizations.

`PointLightComponent` and `SpotLightComponent` own generation-checked scene slots allocated on activation and released on
deactivation. `LocalLightingSceneModule` stores their data in persistent `LocalLightTable` GPU database rows. `LightSystem`
extracts changed component parameters or world transforms after transform propagation; unchanged values never dirty a row.
Each light occupies 32 bytes: full-precision position/range, R11G11B10 color with a float intensity multiplier,
octahedral SNORM16x2 direction, and two UNORM16 half-angles (with a separate point-light sentinel). Packing angles avoids
loss of narrow spot cones near cosine 1. The database uploads only dirty pages through the same path as meshes. Freed rows are disabled before slot reuse, and
cluster masks index stable row slots. Only view-dependent cluster constants and masks are rebuilt each frame.
Both expose `LightUnit` (candela or lumen), `LightColorMode` (linear RGB or temperature), intensity, range in meters and
color temperature in kelvin (1000�40000 K). Temperature integrates a blackbody spectrum against the same CIE matching
functions as the sky and normalizes luminance. Point lumen values divide by 4 pi; spot lumen values integrate the smooth
inner/outer cone profile. Spot angles are half-angles in radians and local +Z is the emission axis. Transform scale does
not change light range. Illumination uses inverse-square falloff with a smooth finite-range window and the existing
pre-exposure. All three lights set `m_castsShadows`, which opts a light into virtual shadow maps: a spot light takes one
perspective map and a point light six cube faces, each with four mips, in the page table and atlas of the directional shadows.
A camera view shadows at most 16 maps, chosen by screen coverage. The `local-shadow` debug mode shows their visibility.

Materials with a `ForwardTransparency` technique select `DrawTags::Transparent`; opaque meshes select `DrawTags::Visibility`.
Transparent objects are culled separately against the opaque depth pyramid and do not write opaque occlusion history or
depth. Their `ShadowPageMark` technique requests the shadow pages they sample, so they receive directional and local shadows.
`TransparentPBR.mat.luau` demonstrates independent target blends, a constant base color/opacity and roughness/metallic PBR.
Six bunnies use this material. The world also contains two colored point lights and one spotlight.

The forward pass accumulates weighted premultiplied lighting and multiplicative revealage in separate targets, then
composites onto HDR color. This weighted blended order-independent transparency avoids object sorting and handles
intersecting meshes, but approximates layered alpha compositing; refraction, transmission and shadows cast by
transparent objects are not implemented. Transparent objects are excluded from the opaque visibility/GBuffer debug views.

## Alpha tested geometry

`AlphaTestedPBR.mat.luau` renders cut-out surfaces through the regular visibility buffer path. Its `DepthVisibility`
and `ShadowDepth` techniques keep the shared mesh shaders but use the material's own pixel shaders,
`AlphaTestedPBRVisibility.ps.hlsl` and `AlphaTestedPBRShadowDepth.ps.hlsl`. These discard pixels whose base color alpha
is below `AlphaCutoff`. The techniques set `MATERIAL_ATTRIBUTES=1`, so the mesh shaders also output the vertex UV and the
material instance row. The pixel shaders read the parameter block with the material's `MaterialParameters` struct, from
`AlphaTestedPBR.hlsli`, which the surface evaluator shares. The usual per-technique layout check therefore covers them.
`Coverage.hlsli` and `ShadowDepth.hlsli` provide the pass inputs and the shadow depth write for such pixel shaders.

The shader compares raw sampled alpha against the cutoff, so mask textures need coverage-preserving mips built at the same
cutoff. Otherwise averaged mips thin out distant surfaces. The fern textures preserve coverage at 0.5, matching
`FernMaterial`. `TwoSided` (default on) disables culling. Surface evaluation flips the normal on back faces, so both sides
of a leaf are lit. Discarding needs the Vulkan 1.3 `shaderDemoteToHelperInvocation` feature.

Eight static ferns (`Assets/Fern`, four variants of `source/Fern/fern_02.glb`) stand on the back half of the floor.
`FernMaterial.asset` uses BC7 sRGB base color/alpha, a BC5 normal map and a BC4 roughness map.

## Post-process volumes

The camera authors Exposure and ColorGrading in execution order. Every setting has an explicit override checkbox;
unchecked fields retain the effect default. The global profile always applies to that view. Local boxes cannot add effects.
Boxes blend by camera position: full weight inside, falling linearly to zero across the outer blend distance in world units.
Lower priorities apply first; equal priorities use scene slot order. A higher priority overrides only its checked fields.

Walk forward from `(0, 9, -22)` into the box centered at `(0, 9, -12)`: priority 10 blends compensation to -1.5 stops
and saturation to 0.2 over 4 meters. The box at `(0, 9, 0)` overlaps it with priority 20, +1 stop, saturation 1.4,
and a 5-meter transition. The Rendering / Post processing panel shows effective EV100, histogram and active box weights.
The editor inspector can edit the camera profile and both volume components while paused.

Exposure always meters the scene HDR target, independent of its position in the stack, after undoing the view's pre-exposure. A 64-bin histogram excludes black pixels and trims
its selected percentiles. CPU adaptation uses separate exponential response rates for brightening and darkening;
manual mode applies EV100 immediately. Exposure is `2^(compensation - EV100) / 1.2`. Readbacks never block rendering.
Local lights keep their authored intensities in the scene light table; shading applies each view's pre-exposure.
A camera needs the Exposure module: without it the view shades at exposure 1.

FSR3 and Tonemap are regular view modules rather than post-process modules. Post-process modules add passes in two
stages around the upscaler: at render resolution on the lit scene color (exposure metering, the editor selection
outline) and at output resolution on the upscaled color. Tonemap then maps the result onto the presentation target,
applying the resolved ColorGrading saturation. The box centered at `(0, 9, -12)` deliberately reduces saturation
to 0.2; its gray appearance is color grading rather than automatic exposure.
