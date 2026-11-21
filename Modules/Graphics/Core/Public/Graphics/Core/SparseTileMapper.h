#pragma once
#include <Core/Jobs/WaitGroup.h>
#include <Graphics/Core/Texture.h>
#include <festd/span.h>

namespace FE::Graphics::Core
{
    //! Tiles of a mip are numbered row-major over the tile grid of that mip.
    struct TextureTileRange final
    {
        uint32_t m_mip = 0;
        uint32_t m_firstTile = 0;
        uint32_t m_tileCount = 0;
    };


    //! Texel extent of one tile. The extent is the same for every mip that is not packed into the mip tail.
    struct TextureTileShape final
    {
        uint32_t m_width = 0;
        uint32_t m_height = 0;

        [[nodiscard]] bool IsValid() const
        {
            return m_width != 0 && m_height != 0;
        }
    };


    enum class TextureMappingResult : uint8_t
    {
        kSucceeded,
        kOutOfMemory,
        kFailed,
    };


    //! Binds memory to the tiles of partially resident textures on a background thread.
    struct SparseTileMapper : public Memory::RefCountedObjectBase
    {
        //! Returns an invalid shape when 2D textures of the format cannot be partially resident.
        [[nodiscard]] virtual TextureTileShape GetTileShape(Format format) const = 0;

        //! The byte size of one tile, which is also the granularity of the mip tail.
        [[nodiscard]] virtual uint32_t GetTileByteSize() const = 0;

        //! Creates the image of a 2D, single-layer texture without memory. Fails when the format cannot be tiled.
        virtual bool InitializeReservedTexture(Texture* texture, ResourcePool* pool) = 0;

        //! The first mip of the mip tail, which is mapped as a whole with the first mapping request of the texture.
        [[nodiscard]] virtual uint32_t GetMipTailFirstMip(const Texture* texture) const = 0;
        [[nodiscard]] virtual uint32_t GetMipTailByteSize(const Texture* texture) const = 0;

        //! Mips packed into the mip tail report zero tiles.
        [[nodiscard]] virtual uint32_t GetMipTileCount(const Texture* texture, uint32_t mip) const = 0;

        //! Maps or unmaps tile ranges and retains the texture until the completion is signaled. The caller owns the
        //! result until then. Unmapping requires every GPU use of the affected tiles to have completed.
        virtual void Execute(Texture* texture, festd::span<const TextureTileRange> ranges, bool map, TextureMappingResult& result,
                             WaitGroup* completion) = 0;
        virtual void Drain() = 0;

        //! Device memory of the tile heaps, including the free tiles of partially used heaps.
        [[nodiscard]] virtual uint64_t GetAllocatedBytes() const = 0;

        //! Device memory bound to texture tiles and mip tails.
        [[nodiscard]] virtual uint64_t GetMappedBytes() const = 0;
    };
} // namespace FE::Graphics::Core
