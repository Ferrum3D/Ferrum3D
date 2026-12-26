# Asset pipeline

This page describes the implementation in `Tools/AssetBuilder`. For the commands see
[Building assets](../user-guide/assets.md), and for loading at runtime see [Asset manager](core/asset-manager.md).

## Data flow

```text
source file (.glb, .png, .mat.luau)     in a source depot, any version control
        | import
        v
definition (.asset)                      authored, committed
        | build
        v
artifact (data + metadata)               in the catalog, produced by tools
        | IO::AssetManager
        v
object in the running game
```

A definition lists one or more *products*. Each has a permanent asset ID, a type, build settings and dependencies.
Importing again keeps the IDs and the settings, and updates the rest.

Builds never change definitions. The state of previous builds is kept in `.ferrum-build` in the output directory. Deleting it
costs a rebuild and nothing else.

## Depots

A depot is a directory with definitions, passed with `--depot`. The *source root*, to which source paths are relative, is
marked by a file named `.ferrum-source-depot-root`: the marked directory inside the depot, or else the nearest marked parent. A depot without one can contain only definitions without
sources.

Depots are not part of `project.json`, because the sources of a game can be in a different version control system
anywhere on the machine.

## When a product is rebuilt

The build key contains the inputs, the build settings, the version of the compiler, and the serialization version and schema
of the asset type. If the key is the same, the build is skipped. Products are built in the order of their hard dependencies and
independent ones in parallel.

A dependent is rebuilt when a product that it reads changes. Materials, for example, read the built material library from the
catalog.

## Adding an asset type

An asset type is any reflected, serializable type. Without a compiler, its product is simply the serialized build settings. This
is enough for data that is authored in the engine: worlds, collections, input mappings.

If building it takes work, add a compiler:

1. Derive from `AssetCompilerBase` in `AssetCompilers.h` with the asset type and the type of its build settings.
2. Declare `kVersion` and `Build`. Increase the version when the output changes but its serialization doesn't.
3. If the compiler reads files other than the source of the definition, declare `CollectInputs` and `ReadInputs`. Otherwise a
   change to those files doesn't trigger a rebuild.
4. Add it to the list of compilers used by `FindCompiler`.

Keep `AssetDepot` and the pipeline free of checks for particular types.

If the asset needs runtime state such as GPU resources, also write a [streamer](core/asset-manager.md#adding-runtime-state-to-a-type).
Give the type a `Validate` function if values can be wrong: it runs when the asset is built and when it is loaded.

## Asset server

`AssetBuilder::AssetServer` keeps a catalog up to date. On start it asks the change journal of the volume what has changed
since the previous run, or checks every asset if there is no journal. While running, it waits until changes settle and
rebuilds what they affect. `ferrum status` reads its state from a pipe.

## Artifact files

Below the catalog root:

```text
artifacts/metadata/<platform>/<2>/<2>/<asset-id>.meta
artifacts/data/<2>/<2>/<artifact-id>.bin
```

`<2>` stands for two characters of the ID that follows: the first two, then the next two.

Metadata is the JSON serialization of `IO::ArtifactRecord`. It contains the asset ID, artifact ID and type, the dependencies,
and the *payloads*, which are ranges of the data file:

- `m_filePath` is empty for the default data file, or a relative path inside the store.
- A payload is divided into chunks that cover it without gaps. Each is compressed separately and has a checksum of its
  uncompressed bytes.
- A decompressed payload is smaller than 4 GiB.

```json
{
  "$type": "bfcd80e4-db85-41f2-b43d-f08ea62aa6ec",
  "$version": 0,
  "$schema": "0x4d3ae890a4a739c5",
  "$value": {
    "m_artifactId": "aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaaa",
    "m_assetId": "11111111-1111-4111-8111-111111111111",
    "m_assetTypeId": "334f0750-1b4e-4f4c-ac6f-985382d4bd11",
    "m_payloads": [
      {
        "m_resolvedDataSource": { "m_filePath": "", "m_byteOffset": 0, "m_byteSize": 4 },
        "m_chunks": [
          {
            "m_offsetInPayload": 0,
            "m_compressedSize": 4,
            "m_uncompressedSize": 4,
            "m_compressionMethod": 0,
            "m_checksum": { "m_current": 3019424693 }
          }
        ]
      }
    ],
    "m_dependencies": []
  }
}
```

The files in `FerrumCore/Tests/Fixtures/Artifacts` are test data in this format.
