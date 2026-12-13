#include <Core/IO/MemoryStream.h>
#include <Core/Serialization/BinarySerialization.h>
#include <Graphics/Core/PipelineStates.h>
#include <gtest/gtest.h>
#include <new>

namespace FE::Graphics::Tests
{
    namespace
    {
        //! A blend state whose padding bytes hold the given value, as uninitialized memory would.
        struct PaddedBlendState final
        {
            alignas(Core::ColorBlendState) std::byte m_storage[sizeof(Core::ColorBlendState)];

            explicit PaddedBlendState(const std::byte padding)
            {
                memset(m_storage, festd::to_underlying(padding), sizeof(m_storage));

                Core::TargetColorBlending blend = Core::TargetColorBlending::kDisabled;
                blend.m_sourceFactor = Core::BlendFactor::kSrcColor;
                blend.m_blendEnabled = true;
                auto* state = std::launder(reinterpret_cast<Core::ColorBlendState*>(m_storage));
                for (Core::TargetColorBlending& target : state->m_targetBlendStates)
                    memcpy(&target, &blend, sizeof(blend));

                const bool enableIndependentBlend = true;
                memcpy(&state->m_enableIndependentBlend, &enableIndependentBlend, sizeof(enableIndependentBlend));
            }

            [[nodiscard]] const Core::ColorBlendState& Get() const
            {
                return *std::launder(reinterpret_cast<const Core::ColorBlendState*>(m_storage));
            }
        };


        festd::pmr::vector<std::byte> Serialize(const Core::ColorBlendState& state)
        {
            IO::WriteOnlyMemoryStream stream;
            Serialization::TaggedBinaryFormat format;
            Serialization::SerializationContext writer(&stream, format);
            EXPECT_EQ(writer.Store(state), Serialization::ResultCode::kSuccess);

            festd::pmr::vector<std::byte> bytes;
            stream.DumpAll(bytes);
            return bytes;
        }
    } // namespace


    TEST(PipelineStates, ColorBlendStateBytesIgnorePadding)
    {
        const PaddedBlendState zeroed{ std::byte{ 0x00 } };
        const PaddedBlendState filled{ std::byte{ 0xCD } };

        const festd::pmr::vector<std::byte> zeroedBytes = Serialize(zeroed.Get());
        const festd::pmr::vector<std::byte> filledBytes = Serialize(filled.Get());
        ASSERT_FALSE(zeroedBytes.empty());
        EXPECT_TRUE(zeroedBytes == filledBytes);
    }
} // namespace FE::Graphics::Tests
