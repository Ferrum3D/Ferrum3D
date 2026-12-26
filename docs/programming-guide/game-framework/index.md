# GameFramework

`FeGameFramework` connects the entity runtime to the engine: transforms, cameras, meshes, lights, physics, streaming, and the
application that runs them. It depends on [Framework](../framework/index.md) and [Graphics](../graphics/renderer.md).
Components and systems that need either the renderer or transforms belong here, not in Framework.

| Area | Components | System or service |
|---|---|---|
| [Transforms](transforms.md) | `TransformComponent`, `NonUniformScaleComponent`, `DynamicTagComponent` | `TransformationSystem` |
| [Physics](physics.md) | `PhysicsBodyComponent` | `WorldPhysicsService`, `PhysicsSystem` |
| [Meshes](graphics.md#meshes) | `MeshComponent` | `WorldGraphicsSceneService`, `MeshSystem` |
| [Cameras](graphics.md#cameras) | `CameraComponent`, `CameraMovementComponent` | `CameraSystem`, `CameraMovementSystem` |
| [Lights](graphics.md#lights) | `PointLightComponent`, `SpotLightComponent` | `LightSystem` |
| [Post processing](graphics.md#post-processing) | `PostProcessComponent`, `PostProcessVolumeComponent` | `PostProcessSystem` |
| [Streaming](../framework/worlds.md#streaming) | None | `WorldStreamingService` |

## The application

`GameFramework::Application` owns the window, the graphics device, the renderer, the asset streamers and the world. A game
without special needs uses it as it is. `CreateGame` in the project's library returns the application, see
[Projects](../../user-guide/projects.md#adding-gameplay-code).

Derive from it to change behavior:

| Override | To |
|---|---|
| `PrepareWorldDefinition` | Add systems and services to every world that is loaded |
| `OnWorldLoaded`, `OnWorldUnloading` | Set up and release state for a world |
| `BeforeWorldUpdate` | Change the world at the safe point before each update |
| `ScheduleWorldUpdate`, `ScheduleWorldFixedUpdate` | Insert phases and stages |
| `BuildRenderRequest` | Render more views, or into other targets |
| `DrawImGuiWindows` | Add debug windows |

`GameFramework::ApplicationExtension` offers similar hooks to an optional layer that several applications share. The
development tools attach this way, so the application doesn't know about them. Prefer an extension for code that is not
part of the game.

## The frame

1. Poll the window and input, and tick the asset manager.
2. Call `BeforeWorldUpdate`. The world is at a safe point.
3. Run the fixed steps that are due, each with the phases `PreUpdate`, `Update` and `PostUpdate` of `Framework::Phases`.
4. Run the update with the phases `Input`, `Transformation` and `GraphicsExtraction` of `GameFramework::Phases`.
5. Draw the ImGui windows and build the render request.
6. Render on worker threads while the next frame begins.

Schedule a new phase in the override of `ScheduleWorldUpdate`. If a system uses a phase that no application schedules, the
schedule asserts.

`Renderer::WaitForScene` separates a frame's rendering from changes to the scene. The application calls it before
the world updates and before ImGui windows are drawn, so both may change scene state. Code outside these hooks must call it
itself.

## Startup

Startup never blocks on assets. The first frames load the shader assets and fonts, compile the global pipelines and present a
cleared window. The world starts loading when the shaders are available. A global pipeline that fails to compile ends the
application with exit code 1.

Run the application on the main job fiber: `Initialize`, `Run`, `Shutdown`, and then stop the job system. `FerrumCli::Main`
does this for projects.
