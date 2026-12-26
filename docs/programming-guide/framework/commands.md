# Commands and epochs

Entities are created, destroyed and restructured through command lists. The changes are applied together at a safe point, so
queries never see a half-changed world.

```cpp
Framework::EntityCommandList commands(world);
const auto root = commands.CreateEntity(registry, "Turret");
const auto barrel = commands.CreateEntity(registry, "Barrel");
commands.AddComponent(root, HealthComponent{ 50.0f });
commands.AddComponent<GameFramework::TransformComponent>(barrel);
commands.SetParent(barrel, root);
world.Submit(std::move(commands));
```

`CreateEntity` returns a token that is valid only in this list. Existing entities are addressed by `EntityID`.

## When changes become visible

An epoch is one update of the world:

1. `BeginUpdate` applies submitted commands, advances loading and collects the work of all systems.
2. `ExecuteSchedule` runs the queries.
3. `EndUpdate` releases the epoch's data.

- Entities and components submitted during an epoch become visible in the next one at the earliest. Those that load assets
  appear when loading is complete.
- Changes to existing entities can be applied at the next safe point. Changes that refer to a token wait for that entity.
- A replaced component keeps its old value and assets until the new value is ready.
- Before the first `BeginUpdate`, `CommitBootstrap` applies changes immediately.

`EntityWorld::Apply` applies a list at once. It is meant for tools that work between updates, such as the editor.

## Rules

- One thread records a list. `Submit` can be called from any thread, so each job can record its own.
- Lists must be submitted or destroyed before their world.
- Within one list the last value wins. Two independent lists that edit the same entity in the same commit are rejected,
  because their order would depend on timing.
- Destroying an entity destroys its descendants. Detach the children first to keep them.
- A list is applied completely or not at all. A stale target, a hierarchy cycle or an invalid value rejects it.

## Changing component values

Systems that process many entities write through a [query](queries.md) with a non-const term. For single edits, record a
replacement of the component. Never write through a pointer you got from an entity: change tracking doesn't notice it, so
transforms, rendering and physics keep the old value.

## Reparenting

`SetParent` preserves the world transform by default. GameFramework calculates the new local transform and rejects the list if
the result can't be represented, see [Transforms](../game-framework/transforms.md#reparenting). Pass
`ReparentMode::kPreserveLocal` when you build a hierarchy whose local values are already relative to the parent.
