# Framework

`FeFramework` contains the entity runtime, world assets, input, the platform window layer and the project settings. It
depends only on Core and needs no graphics device. Engine-specific components and systems, such as transforms, physics
and rendering, belong in [GameFramework](../game-framework/index.md).

## Concepts

| Term | Meaning |
|---|---|
| `Framework::EntityWorld` | Owns entities, runs systems and services. Several worlds can exist independently. |
| `Framework::Entity` | A node in a hierarchy with a UUID, a name and components |
| Component | A reflected struct with data, and optionally lifecycle hooks |
| `Framework::EntityRegistry` | A group of entities that is loaded and unloaded together. Queries see all active registries. |
| `Framework::WorldSystem` | Code that runs queries over components in each update |
| `Framework::WorldService` | An object that belongs to a world and offers functions to components and systems |
| `Framework::EntityCommandList` | Recorded structural changes, applied at a safe point |
| Epoch | One update of a world, between `BeginUpdate` and `EndUpdate` |

## Adding gameplay

Most features need these steps:

1. Define a [component](components.md) with the authored data.
2. Write a [system](queries.md) that processes it with a query.
3. Create, change and destroy entities with [commands](commands.md).
4. Register the system in the world asset, or in the application, see [Worlds](worlds.md#systems-and-services-of-a-world).

A minimal system:

```cpp
struct MovementSystem final : public Framework::WorldSystem
{
    FE_RTTI("<UUID>");
    FE_RTTI_Reflect();

    void Update(Framework::EntityUpdateContext& context) override
    {
        const float deltaSeconds = context.m_deltaSeconds;
        Framework::Query<const VelocityComponent, PositionComponent>::Create().Traverse(
            context,
            Framework::Phases::Update,
            [deltaSeconds](const VelocityComponent& velocity, PositionComponent& position) {
                position.m_value += velocity.m_value * deltaSeconds;
            });
    }
};
```

## Where to read more

- [Components and lifecycle](components.md): defining components, hooks, asset references
- [Commands and epochs](commands.md): when changes become visible
- [Queries and scheduling](queries.md): access rules, ordering, parallel execution, change tracking
- [Collections, worlds and snapshots](worlds.md): entities in assets, placements, saving
- [Input](input.md): actions, mappings and contexts
- [Entity runtime internals](internals.md): storage and implementation, for work on Framework itself
