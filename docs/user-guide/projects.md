# Projects

A project is a directory with a `project.json`. The smallest one has no code: it consists of the file and assets, and runs with the
engine's `ferrum.exe` (target `FerrumCli`).

## project.json

```json
{
    "$type": "5410B504-4343-4C2D-8F5C-F2BE7AD2375A",
    "$typename": "FE::Framework::Project",
    "$version": 0,
    "$schema": "0x893c328e909ce5a4",
    "$value": {
        "m_name": "My Game",
        "m_assetDirectory": "Assets",
        "m_world": "AAA69126-4427-4055-B1C4-04013AAE10A0"
    }
}
```

| Field | Meaning |
|---|---|
| `m_name` | Name of the game and title of its window |
| `m_assetDirectory` | The catalog with built assets, relative to the file |
| `m_world` | The world that opens first |
| `m_shaderDirectory` | Optional shader sources of the project's code, relative to the file |

Source assets are not mentioned here, because they may be somewhere else. Asset commands take them as `--depot`.

## Adding gameplay code

Describe the project in CMake with `fe_add_game_project`:

```cmake
fe_add_game_project(MyGame
    LIBRARY_DIRECTORY MyGame_Lib
    MAIN main.cpp
    PROJECT_FILE project.json
    FOLDER Games)
```

| Argument | Meaning |
|---|---|
| `LIBRARY_DIRECTORY` | Gameplay code, with `Public` and `Private` inside. Required. |
| `MAIN` | The entry point, which must be named `main.cpp`. Required. |
| `PROJECT_FILE` | The `project.json`. Required. |
| `EDITOR_DIRECTORY` | Optional editor code |
| `SHADER_DIRECTORY` | Optional shaders whose headers the C++ code includes |
| `LINK_LIBRARIES`, `EDITOR_LINK_LIBRARIES` | More libraries for the gameplay and editor code |
| `FOLDER` | Folder in the Visual Studio solution |

This creates the library `MyGame_Lib` and the executable target `MyGame`, which is written to
`cmake-build/<preset>/MyGame/<config>/ferrum.exe`.

Copy `main.cpp` and the library of `Samples/GameSample` as a start. `DescribeProject` tells the engine how to create the
application:

```cpp
FerrumCli::ProjectDescriptor DescribeProject()
{
    FerrumCli::ProjectDescriptor project;
    project.m_createGame = &CreateGame;
    return project;
}


GameFramework::Application* CreateGame(FerrumCli::LaunchContext&)
{
    return Memory::DefaultNew<GameFramework::Application>();
}
```

A project with reflected types must be listed in `scripts/codegen.py`, see
[Codegen](../programming-guide/codegen.md#running-codegen). Continue with
[Adding gameplay](../programming-guide/framework/index.md#adding-gameplay).

## Adding editor code

Put it into a separate directory and pass that as `EDITOR_DIRECTORY`. It becomes the library `MyGame_Editor`, which shipping builds
leave out. In `main.cpp`, set `m_createEditor` inside `#if FE_DEVELOPMENT`. If the editor code has reflected types, also call its
[linker anchor](../programming-guide/codegen.md#linker-anchors) at the start of `main`. Projects without `m_createEditor` get the
engine's editor. See
[Extending the editor](../programming-guide/editor.md#extending-the-editor-for-a-project).
