# Physics

Rigid bodies are simulated by Jolt. To use physics, a world lists `GameFramework::WorldPhysicsService` and
`GameFramework::PhysicsSystem`.

## Bodies

`GameFramework::PhysicsBodyComponent` contains one or more shapes. A shape is a sphere, box, capsule or cylinder, defined
inline or in a shared `GameFramework::PhysicsShapeAsset`, which takes precedence. Several shapes form one compound body.

- Box sizes are half extents. The length of capsules and cylinders is half the height of the cylindrical part, along Y.
- Units are meters, kilograms and seconds.
- A body must be at a transform root: it needs a `TransformComponent`, and its parent must not have one.

| Motion type | Behavior |
|---|---|
| `kStatic` | Doesn't move. Changing its transform teleports it. |
| `kDynamic` | Moved by the simulation, which writes the transform. Changing the transform teleports it. |
| `kKinematic` | Moves towards its authored transform and pushes dynamic bodies |

## Changing bodies

Scale, shapes, mass and material are fixed when the body is created. Replace the `PhysicsBodyComponent` to change them, also
after changing the scale. A scale that a shape doesn't support, such as a non-uniformly scaled sphere, makes activation fail.

Velocities are fields of the component. They are updated after each step, so snapshots preserve motion.

## Simulation

Physics runs in [fixed steps](../framework/queries.md#fixed-steps) of 1/60 second:

1. `PreUpdate` sends authored changes to the simulation.
2. `Update` simulates.
3. `PostUpdate` writes transforms and velocities of the bodies that moved.

Bodies at rest report no change, so they cost nothing in transforms and rendering.

Scenes with fewer than 16 active bodies are simulated on the calling fiber; larger ones use jobs.

## Not supported

Mesh colliders, soft bodies, characters, constraints and contact callbacks are not available.

## Measuring

The disabled test `PhysicsFixture.DISABLED_StepBenchmark` measures a simulation step. Run it in a release build:

```powershell
cmake-build/windows-release-msvc/Release/FeGameFrameworkTests.exe --gtest_filter=PhysicsFixture.DISABLED_StepBenchmark --gtest_also_run_disabled_tests
```
