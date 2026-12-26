# Memory

Every allocation goes through one entry point, so that it can be tracked, profiled and checked for leaks. Never use
`operator new`, `malloc` or standard library types that allocate, such as `std::vector` or `std::function`. The containers
and smart pointers in `festd` use the engine's allocator and are the default choice.

## Choosing where to put data

Prefer the first row that fits:

| Situation | Use |
|---|---|
| Small size limit known at compile time | An array on the stack, `festd::fixed_vector`, `festd::fixed_string` |
| Usually small, sometimes large | `festd::inline_vector`, `festd::inline_string` |
| Temporary data in a job | `Memory::FiberTempAllocator` with `festd::pmr::vector` |
| Many allocations that end together | `Memory::LinearAllocator` |
| Many objects of one type, created and destroyed at any time | `Memory::Pool`, or `Memory::SpinLockedPool` when shared by threads |
| Shared ownership | `Rc` |
| One owner | `festd::unique_ptr` |
| Data that lives until the process exits | `Env::GetStaticAllocator` with `StaticAllocatorType::kLinear` |
| Anything else | `Memory::DefaultNew` and `Memory::DefaultDelete` |

Inline containers make structs and stack frames larger. Use a plain `festd::vector` when the common case doesn't fit in the
inline storage anyway, or when the struct is stored in large arrays.

## The default heap

`Memory::DefaultAllocate`, `Memory::DefaultReallocate` and `Memory::DefaultFree` are the raw entry points.
`Memory::DefaultNew` and `Memory::DefaultDelete` construct and destroy objects on the same heap:

```cpp
Request* request = Memory::DefaultNew<Request>(path);
// ...
Memory::DefaultDelete(request);
```

`festd::unique_ptr` is `std::unique_ptr` with a deleter for this heap, which is why it is allowed and a plain
`std::unique_ptr` is not.

Debug builds put a debug heap below these functions. It records the call stack of each allocation and prints the
allocations that were not freed when the process exits. Tracy also shows allocations when profiling is enabled.

## Temporary memory in jobs

`Memory::FiberTempAllocator` allocates from memory that belongs to the current fiber. Allocation is a pointer increment and
everything is released when the allocator goes out of scope:

```cpp
Memory::FiberTempAllocator temp;
festd::pmr::vector<uint32_t> visible{ &temp };
visible.reserve(instanceCount);
```

- It only works on job fibers. Using it on another thread, or before the job system starts, is undefined behavior.
- Scopes nest. Memory of an outer allocator must not be requested while an inner one is alive.
- Requests that do not fit in a page fall back to the default heap and are freed together with the allocator.

## Allocators

| Allocator | Properties |
|---|---|
| `Memory::LinearAllocator` | Never frees single allocations. `LinearAllocator::Scope`, or a marker, rewinds it. Returns null for requests larger than its page. |
| `Memory::SpinLockedLinearAllocator` | The same behind a spin lock. |
| `Memory::PoolAllocator`, `Memory::Pool` | Fixed-size blocks from pages. `Pool<T>` constructs and destroys objects. |
| `Memory::LockedPool`, `Memory::SpinLockedPool` | Pools for several threads. |
| `Memory::TLSFAllocator` | A general allocator with constant-time operations over memory that you provide. |
| `Memory::FixedBlockAllocator`, `Memory::StackTempAllocator` | Linear allocation from a fixed block; returns null when it is full. |
| `Memory::BuddyAllocator`, `Memory::RingBufferAllocator` | Manage offsets instead of pointers, so they can divide GPU buffers. |

The allocators that return pointers are `std::pmr::memory_resource`s and work with the containers in `festd::pmr` and with
`Memory::New` and `Memory::Delete`. Pass an allocator to a function as `std::pmr::memory_resource*` when the caller should
decide where the result lives.

## Shared ownership

Objects derived from `Memory::RefCountedObjectBase` carry their own reference count and are held by `Rc`:

```cpp
const Rc<WaitGroup> completion = WaitGroup::Create();
```

Copying an `Rc` is an atomic increment, so pass `T*` to functions that only use the object, and `Rc<T>` to those that keep
it. Types that come from a pool or an arena override `DoRelease` to return themselves to it. There are no weak
pointers: break cycles by making one direction a raw pointer.

## Virtual memory

The virtual memory functions in `Core/Memory/Memory.h` reserve address space and commit pages. Use them for arrays that grow
without moving, not for general allocation.
