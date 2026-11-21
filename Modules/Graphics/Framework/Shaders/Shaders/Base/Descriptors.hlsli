#pragma once
#include <Shaders/Base/BaseTypes.hlsli>

//! Descriptor wrappers index the descriptor heap with an index that must be uniform across the wave. Their NonUniform
//! variants decorate the index as non-uniform, for descriptors that may differ between the lanes of a wave, such as the
//! textures of materials. The NonUniform variants are also valid for uniform indices, and loops use them for that: the AMD
//! compiler keeps the descriptors of undecorated accesses in a loop in vector registers, while decorated accesses with a
//! uniform index load them into scalar registers where they are used.

template<class TResource, class T, uint TDim>
struct ImageSRVDescriptorBase
{
    T Sample(SamplerState s, vector<float, TDim> location)
    {
        return Get().Sample(s, location);
    }

    T SampleNonUniform(SamplerState s, vector<float, TDim> location)
    {
        return GetNonUniform().Sample(s, location);
    }

    T SampleLevel(SamplerState s, vector<float, TDim> location, float lod)
    {
        return Get().SampleLevel(s, location, lod);
    }

    T SampleLevelNonUniform(SamplerState s, vector<float, TDim> location, float lod)
    {
        return GetNonUniform().SampleLevel(s, location, lod);
    }

    T SampleGrad(SamplerState s, vector<float, TDim> location, vector<float, TDim> ddx, vector<float, TDim> ddy)
    {
        return Get().SampleGrad(s, location, ddx, ddy);
    }

    T SampleGradNonUniform(SamplerState s, vector<float, TDim> location, vector<float, TDim> ddx, vector<float, TDim> ddy)
    {
        return GetNonUniform().SampleGrad(s, location, ddx, ddy);
    }

    //! minLod is the most detailed LOD any sample may use. It becomes the MinLod operand, which needs the
    //! shaderResourceMinLod device feature.
    T SampleGrad(SamplerState s, vector<float, TDim> location, vector<float, TDim> ddx, vector<float, TDim> ddy,
                 float minLod)
    {
        return Get().SampleGrad(s, location, ddx, ddy, (vector<int, TDim>)0, minLod);
    }

    T SampleGradNonUniform(SamplerState s, vector<float, TDim> location, vector<float, TDim> ddx, vector<float, TDim> ddy,
                           float minLod)
    {
        return GetNonUniform().SampleGrad(s, location, ddx, ddy, (vector<int, TDim>)0, minLod);
    }

    T SampleBias(SamplerState s, vector<float, TDim> location, float bias, float minLod)
    {
        return Get().SampleBias(s, location, bias, (vector<int, TDim>)0, minLod);
    }

    T SampleBiasNonUniform(SamplerState s, vector<float, TDim> location, float bias, float minLod)
    {
        return GetNonUniform().SampleBias(s, location, bias, (vector<int, TDim>)0, minLod);
    }

    T Load(vector<uint, TDim + 1> location)
    {
        return Get().Load(location);
    }

    T LoadNonUniform(vector<uint, TDim + 1> location)
    {
        return GetNonUniform().Load(location);
    }

    bool IsValid()
    {
        return m_index != kInvalidIndex;
    }

    TResource Get()
    {
        TResource resource = ResourceDescriptorHeap[m_index];
        return resource;
    }

    TResource GetNonUniform()
    {
        TResource resource = ResourceDescriptorHeap[NonUniformResourceIndex(m_index)];
        return resource;
    }

    uint m_index;
};


// clang-format off
template<class T> struct Texture1DDescriptor : ImageSRVDescriptorBase<Texture1D<T>, T, 1> {};
template<class T> struct Texture2DDescriptor : ImageSRVDescriptorBase<Texture2D<T>, T, 2> {};
template<class T> struct Texture3DDescriptor : ImageSRVDescriptorBase<Texture3D<T>, T, 3> {};
template<class T> struct Texture1DArrayDescriptor : ImageSRVDescriptorBase<Texture1DArray<T>, T, 2> {};
template<class T> struct Texture2DArrayDescriptor : ImageSRVDescriptorBase<Texture2DArray<T>, T, 3> {};
template<class T> struct TextureCubeDescriptor : ImageSRVDescriptorBase<TextureCube<T>, T, 3> {};
template<class T> struct TextureCubeArrayDescriptor : ImageSRVDescriptorBase<Texture2DArray<T>, T, 4> {};
// clang-format on


template<class TResource, class T, uint TDim>
struct ImageUAVDescriptorBase
{
    void Store(vector<uint, TDim> location, T value)
    {
        Get()[location] = value;
    }

    void StoreNonUniform(vector<uint, TDim> location, T value)
    {
        GetNonUniform()[location] = value;
    }

    T Load(vector<uint, TDim> location)
    {
        return Get().Load(location);
    }

    T LoadNonUniform(vector<uint, TDim> location)
    {
        return GetNonUniform().Load(location);
    }

    bool IsValid()
    {
        return m_index != kInvalidIndex;
    }

    TResource Get()
    {
        TResource resource = ResourceDescriptorHeap[m_index];
        return resource;
    }

    TResource GetNonUniform()
    {
        TResource resource = ResourceDescriptorHeap[NonUniformResourceIndex(m_index)];
        return resource;
    }

    uint m_index;
};


// clang-format off
template<class T> struct RWTexture1DDescriptor : ImageUAVDescriptorBase<RWTexture1D<T>, T, 1> {};
template<class T> struct RWTexture2DDescriptor : ImageUAVDescriptorBase<RWTexture2D<T>, T, 2> {};
template<class T> struct RWTexture3DDescriptor : ImageUAVDescriptorBase<RWTexture3D<T>, T, 3> {};
template<class T> struct RWTexture1DArrayDescriptor : ImageUAVDescriptorBase<RWTexture1DArray<T>, T, 2> {};
template<class T> struct RWTexture2DArrayDescriptor : ImageUAVDescriptorBase<RWTexture2DArray<T>, T, 3> {};

template<class T> struct GloballyCoherentRWTexture1DDescriptor : ImageUAVDescriptorBase<globallycoherent RWTexture1D<T>, T, 1> {};
template<class T> struct GloballyCoherentRWTexture2DDescriptor : ImageUAVDescriptorBase<globallycoherent RWTexture2D<T>, T, 2> {};
template<class T> struct GloballyCoherentRWTexture3DDescriptor : ImageUAVDescriptorBase<globallycoherent RWTexture3D<T>, T, 3> {};
template<class T> struct GloballyCoherentRWTexture1DArrayDescriptor : ImageUAVDescriptorBase<globallycoherent RWTexture1DArray<T>, T, 2> {};
template<class T> struct GloballyCoherentRWTexture2DArrayDescriptor : ImageUAVDescriptorBase<globallycoherent RWTexture2DArray<T>, T, 3> {};
// clang-format on


template<class TResource, class T>
struct BufferSRVDescriptorBase
{
    T Load(uint index) FE_CONST
    {
        return Get()[index];
    }

    T LoadNonUniform(uint index) FE_CONST
    {
        return GetNonUniform()[index];
    }

    bool IsValid() FE_CONST
    {
        return m_index != kInvalidIndex;
    }

    TResource Get() FE_CONST
    {
        TResource resource = ResourceDescriptorHeap[m_index];
        return resource;
    }

    TResource GetNonUniform() FE_CONST
    {
        TResource resource = ResourceDescriptorHeap[NonUniformResourceIndex(m_index)];
        return resource;
    }

    uint m_index;
};


// clang-format off
template<class T> struct BufferDescriptor : BufferSRVDescriptorBase<Buffer<T>, T> {};
template<class T> struct StructuredBufferDescriptor : BufferSRVDescriptorBase<StructuredBuffer<T>, T> {};
// clang-format on


template<class TResource, class T>
struct BufferUAVDescriptorBase
{
    void Store(uint index, T value)
    {
        Get()[index] = value;
    }

    void StoreNonUniform(uint index, T value)
    {
        GetNonUniform()[index] = value;
    }

    T Load(uint index)
    {
        return Get()[index];
    }

    T LoadNonUniform(uint index)
    {
        return GetNonUniform()[index];
    }

    bool IsValid()
    {
        return m_index != kInvalidIndex;
    }

    TResource Get()
    {
        TResource resource = ResourceDescriptorHeap[m_index];
        return resource;
    }

    TResource GetNonUniform()
    {
        TResource resource = ResourceDescriptorHeap[NonUniformResourceIndex(m_index)];
        return resource;
    }

    uint m_index;
};


// clang-format off
template<class T> struct RWBufferDescriptor : BufferUAVDescriptorBase<RWBuffer<T>, T> {};
template<class T> struct RWStructuredBufferDescriptor : BufferUAVDescriptorBase<RWStructuredBuffer<T>, T> {};

template<class T> struct GloballyCoherentRWStructuredBufferDescriptor : BufferUAVDescriptorBase<globallycoherent RWStructuredBuffer<T>, T> {};
// clang-format on


struct SamplerDescriptor
{
    SamplerState Get()
    {
        return SamplerDescriptorHeap[m_index];
    }

    SamplerState GetNonUniform()
    {
        return SamplerDescriptorHeap[NonUniformResourceIndex(m_index)];
    }

    bool IsValid()
    {
        return m_index != kInvalidIndex;
    }

    uint m_index;
};


#define FE_MAP_BYTE_ADDRESS_BUFFER_METHOD(returnType, method, params, args)                                                      \
    returnType method params                                                                                                     \
    {                                                                                                                            \
        return Get().method args;                                                                                                \
    }                                                                                                                            \
                                                                                                                                 \
    returnType method##NonUniform params                                                                                         \
    {                                                                                                                            \
        return GetNonUniform().method args;                                                                                      \
    }


struct ByteAddressBufferDescriptor
{
    FE_MAP_BYTE_ADDRESS_BUFFER_METHOD(uint, Load, (int address), (address))
    FE_MAP_BYTE_ADDRESS_BUFFER_METHOD(uint2, Load2, (int address), (address))
    FE_MAP_BYTE_ADDRESS_BUFFER_METHOD(uint3, Load3, (int address), (address))
    FE_MAP_BYTE_ADDRESS_BUFFER_METHOD(uint4, Load4, (int address), (address))

    template<class T>
    T Load(int address)
    {
        return Get().Load<T>(address);
    }

    template<class T>
    T LoadNonUniform(int address)
    {
        return GetNonUniform().Load<T>(address);
    }

    ByteAddressBuffer Get()
    {
        ByteAddressBuffer resource = ResourceDescriptorHeap[m_index];
        return resource;
    }

    ByteAddressBuffer GetNonUniform()
    {
        ByteAddressBuffer resource = ResourceDescriptorHeap[NonUniformResourceIndex(m_index)];
        return resource;
    }

    uint m_index;
};


template<class TResource>
struct RWByteAddressBufferDescriptorBase
{
    FE_MAP_BYTE_ADDRESS_BUFFER_METHOD(uint, Load, (int address), (address))
    FE_MAP_BYTE_ADDRESS_BUFFER_METHOD(uint2, Load2, (int address), (address))
    FE_MAP_BYTE_ADDRESS_BUFFER_METHOD(uint3, Load3, (int address), (address))
    FE_MAP_BYTE_ADDRESS_BUFFER_METHOD(uint4, Load4, (int address), (address))

    FE_MAP_BYTE_ADDRESS_BUFFER_METHOD(void, Store, (int address, uint value), (address, value))
    FE_MAP_BYTE_ADDRESS_BUFFER_METHOD(void, Store2, (int address, uint2 value), (address, value))
    FE_MAP_BYTE_ADDRESS_BUFFER_METHOD(void, Store3, (int address, uint3 value), (address, value))
    FE_MAP_BYTE_ADDRESS_BUFFER_METHOD(void, Store4, (int address, uint4 value), (address, value))

    FE_MAP_BYTE_ADDRESS_BUFFER_METHOD(void, InterlockedAdd, (int address, uint value, out uint originalValue),
                                      (address, value, originalValue))
    FE_MAP_BYTE_ADDRESS_BUFFER_METHOD(void, InterlockedAnd, (int address, uint value, out uint originalValue),
                                      (address, value, originalValue))
    FE_MAP_BYTE_ADDRESS_BUFFER_METHOD(void, InterlockedOr, (int address, uint value, out uint originalValue),
                                      (address, value, originalValue))
    FE_MAP_BYTE_ADDRESS_BUFFER_METHOD(void, InterlockedXor, (int address, uint value, out uint originalValue),
                                      (address, value, originalValue))

    FE_MAP_BYTE_ADDRESS_BUFFER_METHOD(void, InterlockedMin, (int address, uint value, out uint originalValue),
                                      (address, value, originalValue))
    FE_MAP_BYTE_ADDRESS_BUFFER_METHOD(void, InterlockedMax, (int address, uint value, out uint originalValue),
                                      (address, value, originalValue))

    FE_MAP_BYTE_ADDRESS_BUFFER_METHOD(void, InterlockedExchange, (int address, uint value, out uint originalValue),
                                      (address, value, originalValue))
    FE_MAP_BYTE_ADDRESS_BUFFER_METHOD(void, InterlockedCompareExchange,
                                      (int address, uint compareValue, uint value, out uint originalValue),
                                      (address, compareValue, value, originalValue))
    FE_MAP_BYTE_ADDRESS_BUFFER_METHOD(void, InterlockedCompareStore, (int address, uint compareValue, uint value),
                                      (address, compareValue, value))

    template<class T>
    T Load(int address)
    {
        return Get().template Load<T>(address);
    }

    template<class T>
    T LoadNonUniform(int address)
    {
        return GetNonUniform().template Load<T>(address);
    }

    template<class T>
    void Store(int address, T value)
    {
        Get().template Store<T>(address, value);
    }

    template<class T>
    void StoreNonUniform(int address, T value)
    {
        GetNonUniform().template Store<T>(address, value);
    }

    TResource Get()
    {
        TResource resource = ResourceDescriptorHeap[m_index];
        return resource;
    }

    TResource GetNonUniform()
    {
        TResource resource = ResourceDescriptorHeap[NonUniformResourceIndex(m_index)];
        return resource;
    }

    uint m_index;
};

// clang-format off
struct RWByteAddressBufferDescriptor : RWByteAddressBufferDescriptorBase<RWByteAddressBuffer> {};
struct GloballyCoherentRWByteAddressBufferDescriptor : RWByteAddressBufferDescriptorBase<globallycoherent RWByteAddressBuffer> {};
// clang-format on

#undef FE_MAP_BYTE_ADDRESS_BUFFER_METHOD
