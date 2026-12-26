# Collections, worlds and snapshots

Entities reach a world from commands or from assets. All asset types on this page have no source file: they are
serialized objects, created with `ferrum import --asset-type`, see [Building assets](../../user-guide/assets.md).

| Asset | Contents |
|---|---|
| `Framework::EntityCollection` | A reusable hierarchy of entities with their components |
| `Framework::EntityCollectionInstanceAsset` | A placement: one instance of a collection with permanent UUIDs |
| `Framework::EntityWorldAsset` | A world: systems, services, registries with entities and placements |

## Spawning collections

```cpp
const Framework::MaterializationToken spawned = world.SpawnCollection(registry, collectionAssetId);
// In a later update:
if (world.GetMaterializationStatus(spawned).m_state == Framework::MaterializationState::kReady)
    ...
```

Entities spawned at runtime get new UUIDs under a new root. The whole group appears at once, after all of its assets are
loaded. `CancelMaterialization` stops loading, or removes the group if it is already there.

`LoadPlacement` instantiates a placement instead. The UUIDs come from the asset, so other entities and save files can refer
to its members, and loading it again gives the same UUIDs. Requesting a placement that is already loaded returns the existing
token.

## Authoring placements

After you set or change the collection of a placement, call `UpdateBindings`. It keeps the UUIDs of known entities, adds
new ones and removes the others. To duplicate a placement use `MakeIndependentCopy`; a plain copy would claim the same UUIDs,
and the second one would fail to load.

The placement's transform is an ordinary `GameFramework::TransformComponent` on its root.

## Systems and services of a world

A world asset lists its systems and services by type. `Framework::EntityWorldInstance` creates them through reflection, so
they need `FE_RTTI`, `FE_RTTI_Reflect` and a default constructor. Services are created before systems and destroyed after them.

- A **system** processes components.
- A **service** owns something that the world shares, for example the physics simulation. Get it with
  `world.FindService<T>()`. Services are updated in the order in which they are listed.

A service can have a configuration that is stored in the world asset. It is a reflected struct that the service names as its
`Configuration` type, with `Configure` and `CaptureConfiguration` to apply and read it.

An application can add its own services and systems with `EntityWorld::AddService` and `AddSystem`. The world only borrows
these: they must outlive their registration.

## Streaming

`GameFramework::WorldStreamingService` loads placements and unloads registries on request. Unloading while loading is
allowed and cancels the load.

A loaded placement always belongs to a registry. Registries have a persistent key in assets, and a new runtime ID each time.

## Snapshots

`EntityWorldInstance::Capture` stores the current entities, with their authored components, hierarchy and activation state,
as a world asset; `Restore` recreates them. Transient components and `FE_SKIP_SERIALIZING` fields are left out and are rebuilt by
systems.

Capture works only when nothing is pending: no submitted commands, no loading. Otherwise it fails and `GetLastError` names the
reason. Entities that were deleted from a placement stay deleted in the snapshot.
