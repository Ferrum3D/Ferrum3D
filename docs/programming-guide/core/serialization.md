# Serialization

Serialization turns reflected values into bytes or JSON. Add `FE_RTTI_Serialize()` next to the reflection macro of a type,
see [Reflection](reflection.md). Write a serializer by hand only when reflection cannot express the format.

## Choosing a format

| Format | Properties | Used for |
|---|---|---|
| `Serialization::JsonFormat` | Readable, field names, tolerant of changes | Authored `.asset` files, metadata, settings |
| `Serialization::TaggedBinaryFormat` | Compact, fields can be added, removed and reordered | Undo records, data that outlives a build |
| `Serialization::PackedBinaryFormat` | Smallest and fastest; type, version and schema must be identical | Cooked artifacts, which are rebuilt after a change |

## Storing and loading

```cpp
Serialization::TaggedBinaryFormat format;

Serialization::SerializationContext writer(&stream, format);
if (writer.Store(settings) != Serialization::ResultCode::kSuccess)
    return false;

Serialization::DeserializationContext reader(&stream, format);
if (reader.Load(settings) != Serialization::ResultCode::kSuccess)
    return false;
```

`Serialization::LoadDocument` detects which of the three formats a stream contains. Tools use it for files that can be any of
them.

Fields that are missing in JSON or tagged data keep the value they had before loading. So give every field a sensible
default, and start from a new object when old values must not remain.

## Changing a type

Every document stores the type, a version and a schema hash.

- JSON and tagged data survive added, removed and reordered fields. A *renamed* field is a removed and an added one: its old
  value is lost.
- Packed data becomes invalid with any change. Rebuild the assets; the asset builder notices the new schema hash.
- There are no aliases for old names. After renaming a field, edit the authored files.

## Errors

A context remembers the first error and ignores everything after it. A serializer doesn't need to check each field; return
the result of the context at the end.

## Manual serializers

A type can declare `Serialize` and `Deserialize` itself, for example to compute a value or to wrap a third-party type:

```cpp
ResultCode Range::Serialize(SerializationContext& context) const
{
    if (auto object = context.BeginObject())
    {
        object.Field("m_begin", m_begin);
        object.Field("m_end", m_end);
    }

    return context.GetResultCode();
}
```

Deserialization mirrors it with `DeserializationContext`. Specialize `Serialization::Serializer` for types you cannot edit.

- Validate what you read. Files can be damaged or written by hand.
- Use `FE_RTTI_SerializeFields()` when the fields can be generated but the outer steps cannot, such as remapping references
  after loading.
- Return a different schema hash when the format changes, or old packed data will be misread.
- If the type holds asset links or other nested values, also describe its shape, see
  [Types with a custom representation](reflection.md#types-with-a-custom-representation).
