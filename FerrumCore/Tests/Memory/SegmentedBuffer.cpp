#include <Core/Memory/SegmentedBuffer.h>
#include <gtest/gtest.h>

using namespace FE;

namespace
{
    constexpr uint32_t kSegmentCapacity = 256;


    void ExpectValues(const Memory::SegmentedBuffer& buffer, const uint32_t valueCount)
    {
        Memory::SegmentedBufferReader reader{ buffer };
        for (uint32_t expectedValue = 0; expectedValue < valueCount; ++expectedValue)
        {
            uint32_t value = Constants::kMaxU32;
            ASSERT_TRUE(reader.Read(value));
            EXPECT_EQ(value, expectedValue);
        }

        uint32_t value;
        EXPECT_FALSE(reader.Read(value));
    }


    void WriteValues(Memory::SegmentedBufferBuilder& builder, const uint32_t valueCount)
    {
        for (uint32_t value = 0; value < valueCount; ++value)
            builder.WriteBytes(&value, sizeof(value));
    }
} // namespace


TEST(SegmentedBuffer, ShrinkReallocatesSingleSegment)
{
    Memory::SegmentedBufferBuilder builder{ std::pmr::get_default_resource(), kSegmentCapacity };
    WriteValues(builder, 3);

    Memory::SegmentedBuffer buffer = builder.ShrinkAndBuild();
    ASSERT_EQ(buffer.m_segmentCount, 1);
    EXPECT_EQ(buffer.m_segments[0]->m_capacity, 3 * sizeof(uint32_t) + sizeof(Memory::SegmentedBuffer::Segment));
    ExpectValues(buffer, 3);
    buffer.Free();
}


TEST(SegmentedBuffer, ShrinkKeepsMultipleSegments)
{
    Memory::SegmentedBufferBuilder builder{ std::pmr::get_default_resource(), kSegmentCapacity };
    WriteValues(builder, 100);

    Memory::SegmentedBuffer buffer = builder.ShrinkAndBuild();
    EXPECT_GT(buffer.m_segmentCount, 1);
    ExpectValues(buffer, 100);
    buffer.Free();
}


TEST(SegmentedBuffer, ShrinkEmptyBuilder)
{
    Memory::SegmentedBufferBuilder builder{ std::pmr::get_default_resource(), kSegmentCapacity };
    Memory::SegmentedBuffer buffer = builder.ShrinkAndBuild();
    EXPECT_EQ(buffer.m_segmentCount, 0);
    buffer.Free();
}
