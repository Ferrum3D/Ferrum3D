# GameSample

GameSample is a project without gameplay code. It shows how a project is set up, and its world exercises physics, input, streaming
and most of the renderer.

```powershell
cmake --build cmake-build/windows-debug-msvc --config Debug --target GameSample
```

```powershell
cmake-build/windows-debug-msvc/GameSample/Debug/ferrum.exe --project Samples/GameSample/project.json
```

If the assets are missing or outdated, [build them](assets.md#building-everything).

## Controls

| Input | Action |
|---|---|
| W, A, S, D or arrow keys | Move |
| E, Q | Up, down |
| Hold the right mouse button | Look around |
| Backtick | Console |
| F2 | [Rendering window](rendering-tools.md) |

## The world

- 50 helmets and bunnies fall onto a floor. They are dynamic rigid bodies with a shared sphere collider.
- Six bunnies are transparent.
- Eight ferns with alpha-tested leaves stand on the back half of the floor.
- Two point lights and a spot light add to the sun and sky.
- Two overlapping volumes change exposure and saturation when you fly through them. The one in front of the start
  position removes most of the color; this is not an error.

## Files

| Path | Contents |
|---|---|
| `project.json` | [Project file](projects.md#projectjson) |
| `main.cpp`, `GameSample_Lib` | The entry point and the gameplay library |
| `Assets/*.asset` | Definitions of materials, meshes and the world |
| `Assets/Input` | Input actions and mappings |
| `Assets/source` | Source files and material scripts |
| `Assets/artifacts` | Built assets |

## Things to try

- Change a key or the look sensitivity in `Assets/Input` while `ferrum serve` is running.
- Change the sun in the **Services** window of the editor.
- Change the tint in one of the material definitions.
- Turn on the debug mode `meshlet` in the Rendering window.
