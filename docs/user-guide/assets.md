# Building assets

Games load *built* assets from the project's catalog, not source files. The engine's build doesn't build assets; run `ferrum`
yourself.

| Term | Meaning |
|---|---|
| Source | A file from another program: `.glb`, `.png`, `.ttf`, or a material script |
| Definition | An `.asset` file that says how to build something. Commit it. |
| Depot | A directory with definitions |
| Catalog | The output directory with the built artifacts |

## Building everything

From the repository root:

```powershell
$ferrum = "cmake-build/windows-debug-msvc/GameSample/Debug/ferrum.exe"
$depots = "Samples/GameSample/Assets;Modules/GameFramework/Assets;Modules/Graphics/Framework/Assets;Modules/Editor/Assets"
& $ferrum build --all --depot $depots --output Samples/GameSample/Assets
```

The three depots of the engine contain input mappings, fonts, shaders, the material library and gizmos. Every project needs them in
its catalog.

Only what changed is built. Assets are built in the order of their dependencies.

To build one asset, use `--asset <path>` instead of `--all`.

## While you work

`serve` keeps running and rebuilds whatever a change affects. A running game or editor loads the new version without a restart:

```powershell
& $ferrum serve --depot $depots --output Samples/GameSample/Assets
```

`status` prints what the server is doing, and its errors:

```powershell
& $ferrum status --output Samples/GameSample/Assets
```

On start the server reads from the file system's journal what has changed since the last run. Pass `--full-scan` to check
everything, or `--no-journal` if the journal isn't available.

## Importing

A new source file needs a definition:

```powershell
& $ferrum import --asset Samples/GameSample/Assets/source/Floor.gltf
```

Import it again after the source has gained or lost parts. The IDs and your settings are kept.

Some assets have no source. Create them with the type's UUID, for example a world:

```powershell
& $ferrum import --asset-type AB1B29E1-D167-43AA-8718-B3F8693FE184 --output Samples/GameSample/Assets/NewWorld.asset
```

Definitions are JSON and can be edited by hand. Worlds are easier to change in the [editor](editor.md).

## Preparing shaders for shipping

Development builds record each shader variant that they compile. `build-shader-cache` compiles the recorded ones into the catalog:

```powershell
& $ferrum build-shader-cache --depot $depots --output Samples/GameSample/Assets
```

## What to commit

Commit sources and definitions. `.ferrum-build` contains the state of the builder and is ignored by Git. Deleting it only costs a
rebuild.

How the pipeline works, and how to add an asset type, is described in the
[programming guide](../programming-guide/assets.md).
