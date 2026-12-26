# Running games and the editor

Each project builds a `ferrum.exe` that is the game, the editor and the asset tool in one. A project without gameplay code can use the
engine's own.

```powershell
cmake-build/windows-debug-msvc/GameSample/Debug/ferrum.exe --project Samples/GameSample/project.json
```

```powershell
cmake-build/windows-debug-msvc/GameSample/Debug/ferrum.exe editor --project Samples/GameSample/project.json
```

Visual Studio passes `--project` when you start the target from there.

## Commands

| Command | Purpose |
|---|---|
| `run` | Run the game. This is the default when there is no command. |
| `editor` | Open the [editor](editor.md) |
| `script run`, `script api` | Run a [script](scripting.md#script-files), write declarations for code completion |
| `mcp` | Connect an [AI agent](mcp.md) |
| `import`, `build`, `serve`, `status`, `build-shader-cache` | [Asset tools](assets.md) |

Shipping builds have only `run`. `ferrum <command> --help` prints the options of a command. Unknown options are errors.

## Options of `run`, `editor` and `script run`

| Option | Effect |
|---|---|
| `--project <path>` | The project file. Required in development builds. |
| `--world <UUID>` | Open another world than the one in the project |
| `--paused` | Start paused |
| `--window <size>` | Window size, e.g. `1920x1080` |
| `--frames <count>` | Exit after this many frames, counted from when the world is ready |
| `--mcp` | Accept connections from [AI agents](mcp.md) |
| `--ecs-validation` | Check the access rules of entity systems |
| `--api-validation`, `--gpu-validation` | [Vulkan validation](rendering-tools.md#validation) |
| `--gpu-timings`, `--gpu-timing-frames <count>` | [Log GPU times](rendering-tools.md#gpu-timings) |
| `--optimized-shaders` | Optimize shaders in debug builds |
| `--shader-packages` | Read shaders from the catalog, as shipping builds do |
| `--no-present-fences` | Present as on devices without swapchain maintenance fences |

## In a running game

Development builds have a console, opened with the backtick key, and the Rendering window, opened with F2.

The executable stores the layout of debug windows in `imgui.ini` (`editor.ini` for the editor) and compiled shaders in
`ShaderCache/`, next to itself. Both can be deleted at any time.
