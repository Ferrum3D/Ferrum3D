# Architecture

## Modules

Each module may use the ones below it, never the ones above.

| Module | Directory | Contents |
|---|---|---|
| `FeCliTools` | `Tools/FerrumCliTools` | Development commands of `ferrum`; not in shipping builds |
| `FeEditor` | `Modules/Editor` | The editor application and its panels; not in shipping builds |
| `FeDevTools` | `Modules/DevTools` | Commands, undo, console, key bindings, MCP; not in shipping builds |
| `AssetBuilder` | `Tools/AssetBuilder` | Import, building and serving of assets |
| `FeCli` | `Modules/FerrumCli` | The `ferrum` command line and launch options |
| `FeGameFramework` | `Modules/GameFramework` | The application, engine components and systems |
| `FeGraphics` | `Modules/Graphics/Framework` | Renderer, scenes, materials, shaders |
| `FeGraphicsCore` | `Modules/Graphics/Core` | Low-level graphics API and its Vulkan backend |
| `FeFramework` | `Modules/Framework` | Entities, worlds, input, windows, project settings |
| `FeScripting` | `Modules/Scripting` | The Luau virtual machine |
| `FeCore` | `FerrumCore` | The runtime library |

## Where does my code belong?

| Code | Place |
|---|---|
| Useful without any engine concept | Core |
| Entity runtime, independent of transforms and graphics | Framework |
| A component or system that uses transforms, physics or graphics | GameFramework |
| A rendering feature | Graphics; its component goes into GameFramework |
| An operation that editors, scripts or agents perform | DevTools, as a [command](devtools.md#writing-a-command) |
| A panel or tool with a user interface | Editor |
| Gameplay of one game | The library of the project |

Boundaries that are easy to violate:

- Framework must build and test without a graphics device and knows nothing about transforms.
- The renderer knows nothing about entities.
- Gameplay scripts can't see the development API.
- `GameFramework::Application` doesn't know the development tools. They attach through extensions.

## Directory layout

```text
FerrumCore/         Core library
Modules/            Engine modules
Tools/              AssetBuilder and the ferrum development commands
Samples/            GameSample
ThirdParty/         Vendored dependencies
cmake/              CMake functions
scripts/            Code generation and documentation scripts
docs/               This documentation
cmake-build/        Everything that is generated; ignored by Git
```

Every module has the same structure:

| Directory | Contents |
|---|---|
| `Public/<Module>` | Headers that other modules may include. Keep them stable and independent of platform and backend. |
| `Private/<Module>` | Everything else, including backend headers |
| `Tests` | Tests of the module |
| `Assets` | Definitions of the module's assets, if any |

In `Modules/Graphics/Core`, shared code is under `Private/Graphics/Core/Common` and Vulkan code under
`Private/Graphics/Core/Vulkan`.

## Third-party code

Code under `ThirdParty` is changed only when the task is about that dependency. Don't reformat it.

## Projects

A game is a [project](../user-guide/projects.md): a `project.json`, a gameplay library, optional editor code and assets. Each
project builds its own `ferrum` executable, which runs the game and, in development builds, the editor and the asset commands.
The engine also builds one for projects without code.

Development executables find the engine's sources through a `.ferrum-engine-root` file that the build writes next to them.
Shipping executables embed `project.json` and need only the cooked assets.
