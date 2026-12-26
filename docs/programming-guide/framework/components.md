# Components and lifecycle

## Defining a component

```cpp
struct FE_META(Framework::Component()) HealthComponent final
{
    FE_RTTI_Reflect("<UUID>");
    FE_RTTI_Serialize();

    float m_health = 100.0f;
};
```

The `Framework::Component` attribute is what makes the type a component. Every world registers all marked types when it is
created, so systems must not register them, and assets can use them before any system runs. Run
[codegen](../codegen.md) after adding one.

| Attribute | Meaning |
|---|---|
| `Framework::Component()` | Authored data that assets and snapshots store |
| `Framework::Component::Transient()` | Runtime state that is never saved |
| `Framework::Component::RuntimeCompanionOf<T>()` | Transient, and added automatically to every entity with `T` |

Mark runtime fields of an authored component with `FE_SKIP_SERIALIZING`. If a field owns something, such as a handle, the copy
constructor must not copy it, because copying a component copies its settings only.

`EntityComponentRegistry::Register` still exists for a policy that applies in one particular world. Call it before the first
instance is created.

## Lifecycle hooks

A component can define these pairs. All of them are optional, and the compiler checks their signatures:

| Hook | Context | Undone by | Use it to |
|---|---|---|---|
| `Load` | `ComponentLoadingContext&` | `Unload` | Start asynchronous work and poll it |
| `Init` | `ComponentContext&` | `Shutdown` | Create runtime state |
| `Activate` | `ComponentContext&` | `Deactivate` | Join systems, such as a scene or the physics world |

`Load`, `Init` and `Activate` return `Framework::LifecycleResult`. Only `Load` may return `kPending`; it is then called again
in later updates. If a hook fails, its counterpart is called to undo partial work.

- The order of hooks between the components of one entity is unspecified. A hook must not use the initialized state of
  another component. When several components are involved, initialize them in a system with an
  [addition filter](queries.md#change-tracking).
- Children are initialized before parents, and parents are activated before children. Teardown visits children first.
- A new hierarchy becomes visible to queries as a whole, after all of it has been activated.
- `Unload` must stop outstanding work before it returns.

## Asset references

Store an `IO::Link` in the component. The runtime loads every hard reference before the component initializes and keeps it
loaded until teardown. Soft links load nothing. An asset that is missing or has the wrong type fails the component.

The application must call `IO::AssetManager::Tick`; Framework does not.

## References to entities

Store `Framework::EntityReference`, not a pointer or an `EntityID`. It holds the UUID of the target, survives saving and
streaming, and is remapped when a collection is instantiated. `Resolve(world)` returns the entity or null if it is not
loaded or not active.

## Validity of pointers

| Value | Valid until |
|---|---|
| Component reference | The next structural commit |
| Entity pointer and `EntityID` | The entity is destroyed. A stale ID never resolves to another entity. |
| Entity UUID | Always; loading the entity again gives the same UUID and a new `EntityID` |
