# Containers and strings

Containers live in the `festd` namespace. Their names and interfaces follow the standard library (they are based on EASTL),
but they allocate through the engine and their `size_type` is `uint32_t`. There is no need to cast `size()`.

## Arrays

| Type | When |
|---|---|
| `festd::vector` | The default growable array |
| `festd::fixed_vector` | The largest size is known; never allocates |
| `festd::inline_vector` | Usually small; allocates only when it outgrows the inline storage |
| `festd::pmr::vector` | The elements live in an allocator that you choose, see [Memory](memory.md) |
| `festd::span` | A function reads or writes elements that someone else owns |
| `SegmentedVector` | Elements must keep their addresses while the container grows |
| `Pow2Array` | A growable array in 16 bytes, for structs that store many of them |
| `ByteBuffer` | Raw bytes with a known size |

Take `festd::span<const T>` as a parameter instead of a reference to a particular container.

`festd::bit_vector` and its fixed variants have a second level of bits that lets iteration skip empty regions. Use them for
dirty sets and free lists that are indexed by a dense ID. Views combine sets with `|` and `&` without a temporary copy.

## Queues

`ConcurrentQueue` is an intrusive first-in, first-out queue behind a spin lock. `ConcurrentOnceConsumedQueue` has a
lock-free push and is emptied in one call, which returns the *newest* node first. Use it to collect results that one thread
processes together, when their order doesn't matter.

## Strings

| Type | When |
|---|---|
| `festd::string_view` | Parameters and pieces of other strings; not null-terminated |
| `festd::string` | Owned text of any length |
| `festd::inline_string` | Text that is usually short, e.g. messages |
| `festd::fixed_string` | Text with a limited length; never allocates |
| `festd::ascii_view` | Literals known to be ASCII, e.g. reflected names |
| `Env::Name` | Identifiers that are compared, hashed or stored often |
| `IO::Path`, `IO::PathView` | File system paths, see [Files and streams](io.md#paths) |

Strings are UTF-8. Convert at the platform boundary with `Str::Utf8ToUtf16` and `Str::Utf16ToUtf8`.

`Env::Name` stores one copy of each distinct text in a global table. It is a 32-bit handle, so comparing two names is an
integer comparison. The table never frees its entries: use names for a bounded set of identifiers such as assets, passes and
settings, not for generated or user-entered text.

## Formatting

`Fmt::Format` uses `{}` placeholders with the usual format specifiers:

```cpp
const festd::string text = Fmt::Format("{} of {} ({:.1f}%)", done, total, percent);
const festd::fixed_string label = Fmt::FixedFormat("Mip {}", mipIndex);
```

- `Fmt::FormatTo` appends to an existing string, which saves an allocation in loops.
- `Fmt::FixedFormat` never allocates; `Fmt::FormatName` returns an `Env::Name`.

Make a type formattable by specializing `Fmt::ValueFormatter`. Derive from the formatter of a similar type to
inherit its format specifiers, as the formatter of `IO::Path` does.

## Parsing and matching

`Str::TryParse` converts text to a number and returns an error for malformed or out-of-range input. Use it for
everything that comes from a user or a file. `Str::Split` splits at a character; if the number of
tokens is limited, the last one contains the rest of the string. `Str::Match` compares with a pattern in which `*` stands for any
text and `?` for one character.
