# Ferrum3D

Ferrum3D is an experimental 3D game engine in C++20 with a GPU-driven Vulkan renderer, an entity framework, an editor and a
Luau development console.

![A scene rendered by Ferrum3D](assets/screenshot.png)

<div class="grid cards" markdown>

- **[User guide](user-guide/index.md)**

    Build the engine, run games and the editor, build assets, and use the tools.

- **[Programming guide](programming-guide/index.md)**

    Decide which part of the engine to use, and learn the rules and reasons behind it.

- **[API reference](api-reference/index.md)**

    Look up types and functions. Generated from the comments in the headers.

</div>

## Quick start

On Windows, with Visual Studio 2026, CMake and Python installed:

```powershell
./configure.bat
```

```powershell
cmake --build cmake-build/windows-debug-msvc --config Debug --target GameSample
```

```powershell
cmake-build/windows-debug-msvc/GameSample/Debug/ferrum.exe editor --project Samples/GameSample/project.json
```

The details are in [Building the engine](user-guide/building.md) and [GameSample](user-guide/game-sample.md).
