#include <AssetBuilder/ArtifactReader.h>
#include <AssetBuilder/ArtifactWriter.h>
#include <Core/Compression/Compression.h>
#include <Core/Serialization/JsonSerialization.h>

namespace FE::AssetBuilder
{
    namespace
    {
        bool ReadRecord(const IO::Path& outputRoot, const IO::AssetID assetId, IO::ArtifactRecord& record)
        {
            const IO::Path metadataPath = ArtifactWriter::GetMetadataPath(outputRoot, assetId);
            auto file = IO::FileStream::Open(metadataPath, IO::OpenMode::kReadOnly);
            if (!file)
            {
                Logger::LogError("Product {} is not built into '{}'", assetId, outputRoot);
                return false;
            }

            Serialization::JsonFormat format;
            Serialization::DeserializationContext context(file->Get(), format);
            if (context.Load(record) != Serialization::ResultCode::kSuccess || record.m_assetId != assetId)
            {
                Logger::LogError("Invalid metadata of product {} at '{}'", assetId, metadataPath);
                return false;
            }

            return true;
        }


        bool ReadPayload(const IO::Path& dataPath, const IO::ArtifactPayloadRecord& payload, festd::vector<std::byte>& result)
        {
            auto file = IO::FileStream::Open(dataPath, IO::OpenMode::kReadOnly);
            const IO::ResolvedDataSource& source = payload.m_resolvedDataSource;
            if (!file
                || (*file)->Seek(static_cast<intptr_t>(source.m_byteOffset), IO::SeekMode::kBegin) != IO::ResultCode::kSuccess)
                return false;

            festd::vector<std::byte> compressed;
            compressed.resize(static_cast<uint32_t>(source.m_byteSize));
            if ((*file)->ReadToBuffer(compressed.data(), compressed.size()) != compressed.size())
                return false;

            for (const IO::ArtifactChunkRecord& chunk : payload.m_chunks)
            {
                if (chunk.m_offsetInPayload + chunk.m_compressedSize > compressed.size())
                    return false;

                const uint32_t offset = result.size();
                result.resize(offset + static_cast<uint32_t>(chunk.m_uncompressedSize));

                const Compression::Decompressor decompressor = Compression::Decompressor::Create(chunk.m_compressionMethod);
                const Compression::DecompressionResult decompressed =
                    decompressor.Decompress(compressed.data() + chunk.m_offsetInPayload,
                                            chunk.m_compressedSize,
                                            result.data() + offset,
                                            chunk.m_uncompressedSize);
                if (decompressed.m_result != Compression::ResultCode::kSuccess
                    || decompressed.m_decompressedSize != chunk.m_uncompressedSize)
                {
                    return false;
                }
            }

            return true;
        }
    } // namespace


    bool ReadBuiltProduct(const IO::Path& outputRoot, const IO::AssetID assetId, const Rtti::Type& type, void* result)
    {
        IO::ArtifactRecord record;
        if (!ReadRecord(outputRoot, assetId, record))
            return false;

        if (record.m_assetTypeId != type.m_id || record.m_payloads.empty())
        {
            Logger::LogError("Product {} in '{}' is not a {}", assetId, outputRoot, type.m_qualifiedName);
            return false;
        }

        const IO::Path dataPath = ArtifactWriter::GetDataPath(outputRoot, record.m_artifactId);
        festd::vector<std::byte> bytes;
        if (!ReadPayload(dataPath, record.m_payloads.front(), bytes))
        {
            Logger::LogError("Failed to read product {} from '{}'", assetId, dataPath);
            return false;
        }

        IO::ReadOnlyMemoryStream stream{ festd::span<const std::byte>{ bytes.data(), bytes.size() } };
        Serialization::TaggedBinaryFormat format;
        Serialization::DeserializationContext context(&stream, format);
        if (context.Load(type, result) != Serialization::ResultCode::kSuccess)
        {
            Logger::LogError("Failed to deserialize product {} from '{}'", assetId, dataPath);
            return false;
        }

        return true;
    }
} // namespace FE::AssetBuilder
