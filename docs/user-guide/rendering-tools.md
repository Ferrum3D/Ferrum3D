# Rendering tools

The Rendering window shows and changes the rendering of the current view. Open it with F2 in a game or with **Window > Rendering** in
the editor. All of its settings are also available as the command `rendering.set`, for scripts and agents. They last until the
world is closed and are not saved.

```lua
rendering.set({ settings = { debugMode = "lod" } })
rendering.set({ settings = { culling = { instanceOcclusionCulling = false } } })
rendering.set({ settings = { shadows = { rayCount = 4, raySampleCount = 8 } } })
```

Only the settings that you name are changed.

| Shadow setting | Meaning |
|---|---|
| `rayCount`, `raySampleCount` | Rays per pixel, samples along each ray |
| `upscaleLevelBias` | Shadow levels added beyond the output resolution when the view is upscaled |
| `maxKernelRadius` | Largest distance in meters around a surface that its shadow rays cross |

## Debug modes

| Group | Modes |
|---|---|
| Geometry | `visibility`, `instance`, `meshlet`, `triangle`, `lod` |
| Reconstructed attributes | `uv`, `normal`, `tangent`, `derivatives`, `depth-error` |
| Surface evaluation | `evaluation-tile`, `evaluation-group`, `surface-route` |
| Surface | `surface-color`, `surface-normal`, `surface-properties`, `surface-emissive` |
| Shadows | `shadow-level`, `shadow-page`, `shadow-factor`, `local-shadow` |

`lod` colors meshes from green, the most detailed level, through yellow and red to blue. Upscaling is off in debug modes, and
transparent objects are not shown in the geometry and surface modes.

## Culling

Each kind of culling and the selection of detail levels can be turned off. The statistics show how many instances, meshlets and
triangles were tested, culled and drawn.

**Freeze culling** keeps the current camera for all culling and draws its frustum in yellow. Fly away to see what that camera
would draw.

## Statistics from scripts

`rendering.stats()` returns the statistics of culling, shadows, exposure and texture streaming. They are a few frames old.

## Repeatable measurements

```powershell
& $ferrum run --project Samples/GameSample/project.json --window 1920x1080 --paused --frames 600 --gpu-timings
```

- Use a release build, or at least `--optimized-shaders`.
- Turn all validation off.
- Place the camera with a command:
  `camera.place({ transform = { translation = vec(0, 9, -22), rotation = euler(10, 0, 0) } })`

### GPU timings

`--gpu-timings` logs the average and the maximum time of each GPU zone over 120 frames. `--gpu-timing-frames` changes the number.

### Tracy

In builds with `TRACY_ENABLE`, the Tracy profiler shows CPU zones and one track per GPU queue: `Vulkan Graphics` and
`Vulkan Async Copy`.

## Validation

| Option | Checks |
|---|---|
| `--api-validation` | Correct use of Vulkan |
| `--gpu-validation` | Shader accesses, on the GPU. Slow. Turns on `--api-validation` as well. |
| `--ecs-validation` | Access rules of entity systems |

All are off by default. Use the first and the last while you develop. Turn them off for measurements and Nsight captures.
