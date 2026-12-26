# Reflection

Reflection describes types at runtime: their name, fields, attributes and structure. Serialization, assets, the editor,
scripts, commands and the command line all work from it. A type that is reflected once is available to all of them.

## Reflecting a type

```cpp
struct FE_META(Framework::Component()) HealthComponent final
{
    FE_RTTI_Reflect("5F0B6E0A-7C1D-4E0B-9C93-5B0E7A5D7A11");
    FE_RTTI_Serialize();

    FE_META(Editor::Range(0.0, 1000.0) + Editor::Tooltip("The entity is destroyed at zero"))
    float m_health = 100.0f;

    //! Runtime state, not saved.
    FE_SKIP_SERIALIZING uint32_t m_lastDamageFrame = 0;
};
```

1. Generate a UUID with `python scripts/generate_uuid.py`. It identifies the type in files, so never change it and never
   copy it to another type.
2. Add the macros.
3. Run `scripts/codegen.py`; see [Codegen](../codegen.md).

| Macro | Purpose |
|---|---|
| `FE_RTTI_Reflect(uuid)` | Reflects a type without virtual functions, inside its definition |
| `FE_RTTI(uuid)` and `FE_RTTI_Reflect()` | Reflect a polymorphic class. `FE_RTTI` alone registers it for dynamic casts without describing its fields. |
| `FE_RTTI_Reflect(type, uuid)` | Reflects a type that you cannot edit, at global scope |
| `FE_RTTI_Serialize()` | Generates serialization of the reflected fields |
| `FE_META(...)` | Attaches attributes to a type or a field; join several with `+` |
| `FE_ENUMNAME(name)` | Sets the display name of an enum value |
| `FE_SKIP_SERIALIZING` | Leaves a field out of generated serialization |

Every concrete class of a polymorphic hierarchy needs its own `FE_RTTI`. A derived class without it reports the type of its
base, which nothing can detect.

## Attributes

An attribute is a constant value of a type derived from `Rtti::MetaAttributeBase`. The attributes in
`Core/RTTI/EditorAttributes.h` control how fields are edited: ranges, units, degrees, colors, icons, tooltips. Modules
define others, such as `Framework::Component`, `Commands::Name` and `Cli::Description`.

`Rtti::TryGetAttribute` finds an attribute of *exactly* the requested type; it does not consider base classes. An attribute
that needs to know the type it is attached to provides `Bind<T>()`, see `Rtti::BindAttributes`.

## Looking types up

```cpp
const Rtti::Type& type = Rtti::GetType<HealthComponent>();
for (const Rtti::FieldInfo& field : type.m_fields)
    Logger::LogInfo("{}", field.m_name);
```

`Rtti::TypeRegistry` finds types by ID. A type is found only if its object file was linked into the executable, see
[Linker anchors](../codegen.md#linker-anchors).

For polymorphic objects, `Rtti::Cast` returns null when the type does not match and `Rtti::AssertCast` asserts. Use the
second when a mismatch would be a bug.

`Rtti::Any` stores a value of any reflected type. It is what scripts, commands and authored components use to
hold values whose type is known only at runtime.

## Shapes

Code that handles arbitrary values switches on the type's `Rtti::TypeShape`: scalar, enum, string, handle, struct, fixed
array, sequence, variant or dynamic. Containers and other template instances have no generated reflection. Their types are
synthesized by `Rtti::ResolveType` when a field uses them.

Use the traversal functions instead of writing a recursion over fields:

- `Rtti::Visit` and `Rtti::VisitConst` visit a value and everything inside it.
- `Rtti::ResolvePath` follows a recorded path.
- `Rtti::CanContainType` tells from the type alone whether a search can succeed.

Never discover the structure of a value by serializing it.

### Types with a custom representation

A type with a manual serializer that wraps a reference or another structure must also specialize `Rtti::Shape`, in the same
header. `IO::Link` and `Input::ActionReference` are examples. Without it, traversal can't see inside the type: the asset
builder misses its dependencies, and entity references in it are not remapped.
