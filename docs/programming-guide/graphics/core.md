# Graphics core

`Modules/Graphics/Core` (`FeGraphicsCore`) is the low-level graphics API: devices, resources, pipelines, shaders and the
frame graph. Everything in `Graphics::Core` is independent of the backend. Vulkan is the only backend, and its code is under
`Private/Graphics/Core/Vulkan`.

Most features need only the frame graph and pipeline sets. Rendering features themselves belong in the
[renderer](renderer.md).

## Frame graph

All GPU work of a frame is recorded as passes in a `Graphics::Core::FrameGraph`. A pass declares the resources that it uses,
and the graph derives barriers and layouts from that.

```cpp
void AddPass(Core::FrameGraph& graph, const Core::TextureView source, const Core::TextureView destination)
{
    auto* passDesc = graph.AllocatePassData<PassDesc>();
    passDesc->m_colorTarget = destination;
    passDesc->m_pipeline = MyPipeline::GetPipeline();
    passDesc->m_constants.m_input = graph.GetSRV(source);
    graph.AddDrawPass("MyPass", passDesc, 3);
}
```

- A pass declares its accesses through the descriptors in its *reflected* constants. That is why constants need
  `FE_RTTI_Reflect`, and why nested structs that hold descriptors need it as well.
- `AddDispatch` and `AddDispatchIndirect` record a compute pass that needs nothing but its push constants.
- `AddPassWithoutBarriers` derives nothing. The caller is responsible for all synchronization.
- Data captured by a pass callback must live until the graph executes. Allocate it with `AllocatePassData` or from
  `GetAllocator`.
- Modules exchange resources through the `Graphics::Core::FrameGraphBlackboard`, which stores one value per type.
- `Graphics::Core::FrameGraphScope` groups passes under a name in profilers and captures.

## Pipelines

Declare the pipelines of a pass as a *pipeline set*, a type derived from `Graphics::Core::GraphicsPipelineVariantSet` or
its compute counterpart. A set enumerates all variants through specializations, such as render target formats
or shader defines. All variants of all sets are compiled at startup, so there is no compilation during the game.


## Working on the Vulkan backend

A resource class of the backend follows this pattern:

- It derives from the interface in `Public`, declares `FE_RTTI`, is `final` and has a private constructor.
- A static `Create` function makes instances, from the object pool of the device where one exists.
- `FE_ENABLE_NATIVE_CAST` lets the backend get its Vulkan handle with `NativeCast`. `ImplCast` converts an interface to its
  implementation.
- Every created object gets a debug name.
- Check results of Vulkan functions with `VerifyVk`.

Create and destroy Vulkan objects through the existing helpers of the device, the pools and the memory allocator. Direct calls that
are scattered over other code make ownership unclear.
