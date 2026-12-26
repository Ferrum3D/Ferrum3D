# Graphics components

Rendering has its own scene, separate from entities. The components on this page describe what should be visible, and systems
copy changes to the scene in the `GraphicsExtraction` phase. `GameFramework::WorldGraphicsSceneService` owns the scene
of a world.

A component joins the scene when it is activated and leaves when it is deactivated. Its runtime handles are not saved.

## Meshes

`GameFramework::MeshComponent` refers to a mesh and its materials. The mesh becomes visible when its assets are ready.

`MeshSystem` updates membership on the main thread and then extracts transforms in parallel. Only changed entities are
processed, so change components through queries or commands. A direct write is not noticed.

## Cameras

Each active `GameFramework::CameraComponent` has its own `Graphics::View` of the scene, and the application renders the
views into the main viewport. If the camera has an invalid transform, the view keeps its last one.

`GameFramework::CameraMovementComponent` is a simple controller that flies the camera with input actions. It
stops while the world is paused.

`WorldGraphicsSceneService::SetCameraViewSettings` sets the debug mode, culling and shadow options of every camera view,
including ones that are created later. They last until the world is unloaded and are not saved. A game's graphics menu can use
it; the `rendering.set` command does.

## Lights

`GameFramework::PointLightComponent` and `GameFramework::SpotLightComponent` share these settings:

- Intensity in candela or lumen.
- Color as linear RGB, or as a temperature in kelvin.
- Range in meters. Light falls off with the square of the distance and fades to zero at the range. Transform scale does not
  affect it.
- Shadows, off by default. Each shadowed light costs shadow maps, see [Shadows](../graphics/lighting.md#shadows).

A spot light shines along its local +Z axis. Its inner and outer angles are half angles, stored in radians.

The sun and the sky are not components. They are configured in the `WorldGraphicsSceneService` of the world asset. In the light's
orientation, +Z points *towards* the light.

## Post processing

`GameFramework::PostProcessComponent` on a camera holds an ordered list of effects: exposure and color grading. Without
exposure the camera renders with an exposure of 1.

`GameFramework::PostProcessVolumeComponent` changes these effects inside a box. Every setting has an override flag; the others
keep the camera's value. A volume has its full weight inside the box, and the weight falls to zero over the blend distance outside it. Volumes
with a higher priority are applied later. A volume can't add an effect that the camera doesn't have.
