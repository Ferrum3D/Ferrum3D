# Asset manager

`IO::AssetManager` loads cooked assets by ID and shares them between everyone who uses them. How they are built is described
in [Asset pipeline](../assets.md).

## Terms

- An **asset** has a permanent `IO::AssetID` and a reflected type.
- An **artifact** is one built version of an asset. Building it again creates a new artifact for the same asset.
- The **catalog** is the directory with the artifacts of a project.

## Referring to assets

| Type | Meaning |
|---|---|
| `IO::Link` | A reference stored in assets and components. Holds the ID only and loads nothing by itself. |
| `IO::Asset` | A counted pointer that keeps the asset and its hard dependencies loaded |
| `IO::AnyAsset` | The same when the type is known only at runtime |
| `IO::AssetPin` | Keeps one particular object, even if hot reload replaces it |

A link is hard by default: the target is loaded before the asset that contains the link and stays loaded with it. Hard links
must not form cycles. Use a soft link (`IO::DependencyKind::kSoft`) for a reference that is loaded on request.

```cpp
struct FE_META(Framework::Component()) MeshComponent final
{
    IO::Link<Graphics::MeshAsset> m_mesh;
};
```

## Loading

```cpp
m_mesh = IO::AssetManager::Load(component.m_mesh);
// In a later frame:
if (const Graphics::MeshAsset* mesh = m_mesh.Get())
    Draw(*mesh);
```

`IO::AssetManager::Load` returns immediately. `Get` returns null until the asset and its hard dependencies are ready, and
stays null when loading fails; `GetState` tells the difference and the asset's error names the dependency that failed.
Releasing the last pointer cancels the load or unloads the asset. A failed asset is loaded again only after every pointer to
it is released.

Reading and deserialization happen in background jobs. `IO::AssetManager::Tick` publishes the results on the main
thread; applications call it once per frame.

## Hot reload

In development builds `Tick` can replace the object behind an `IO::Asset` when its artifact changes:

- Call `Get` again after each tick. Don't keep the raw pointer across frames.
- Hold an `IO::AssetPin` while a job, or an operation of several frames, uses the object. Release it soon, because the old
  object occupies memory until then, and always before the manager shuts down.
- If a reload fails, the previous object stays.

## Adding runtime state to a type

An `IO::Streamer` creates what an asset needs beyond its deserialized fields, such as GPU resources. Register one per type
with `IO::AssetManager::RegisterStreamer` before the first asset of that type is loaded. The manager calls `BeginLoad` when
the hard dependencies are ready, then `PollLoad` every tick while it reports that it is pending, and `Unload` at the end, also
after a failure. Types without such state need no streamer.

If an asset of your type copies data from a dependency, return true from `ReloadsWithDependency`, so that both are reloaded
together.

## Finding references

To list the assets a value refers to, call `IO::VisitAssetReferences`. It walks the reflected structure, so it also finds
links in containers and nested structs. Types that wrap a link must describe their shape, see
[Reflection](reflection.md#types-with-a-custom-representation).
