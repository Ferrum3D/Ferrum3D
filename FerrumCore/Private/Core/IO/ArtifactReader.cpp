#include <Core/IO/ArtifactReader.h>
#include <Core/IO/Async.h>

namespace FE::IO
{
    ArtifactDecodeResult ReadArtifactRecord(const festd::string_view catalogRoot, const AssetID assetId)
    {
        FE_PROFILER_ZONE();

        const ResolvedDataSource source{ ArtifactStore::GetMetaPath(catalogRoot, assetId) };
        festd::pmr::vector<std::byte> bytes;
        const Rc<WaitGroup> done = WaitGroup::Create();
        Async::Batch batch(source, done.Get());
        batch.ReadAppendToEnd(bytes);

        const Rc<Async::IController> controller = Async::Read(batch);
        done->Wait();

        if (controller->GetStatus() != Async::Status::kSucceeded)
        {
            ArtifactMetadataError error;
            error.m_assetId = assetId;
            error.m_code = ArtifactMetadataErrorCode::kIoError;
            error.m_source = source.m_filePath;
            error.m_message = "metadata read failed";
            return festd::unexpected(std::move(error));
        }

        const ArtifactResolutionContext context{ assetId, ArtifactID::kNull, source };
        return ArtifactStore::Decode(bytes, context, catalogRoot);
    }


    bool ReadArtifactObject(const ArtifactRecord& record, const Rtti::Type& type, void* object, festd::inline_string& error)
    {
        FE_PROFILER_ZONE();

        if (record.m_assetTypeId != type.m_id || record.m_payloads.empty())
        {
            error = Fmt::FixedFormat("artifact {} has no {} payload", record.m_artifactId, type.m_qualifiedName);
            return false;
        }

        const ArtifactPayloadRecord& payload = record.m_payloads.front();
        uint64_t size = 0;
        for (const ArtifactChunkRecord& chunk : payload.m_chunks)
        {
            if (chunk.m_uncompressedSize > Constants::kMaxU32 - size)
            {
                error = Fmt::FixedFormat("primary payload of artifact {} is too large", record.m_artifactId);
                return false;
            }

            size += chunk.m_uncompressedSize;
        }

        festd::pmr::vector<std::byte> bytes;
        bytes.reserve(static_cast<uint32_t>(size));

        const Rc<WaitGroup> done = WaitGroup::Create();
        Async::Batch batch(payload.m_resolvedDataSource, done.Get());
        for (const ArtifactChunkRecord& chunk : payload.m_chunks)
        {
            batch.ReadAppend(bytes,
                             chunk.m_compressionMethod,
                             chunk.m_compressedSize,
                             chunk.m_uncompressedSize,
                             chunk.m_offsetInPayload);
        }

        const Rc<Async::IController> controller = Async::Read(batch);
        done->Wait();

        if (controller->GetStatus() != Async::Status::kSucceeded)
        {
            error = Fmt::FixedFormat("payload read failed at '{}'", payload.m_resolvedDataSource.m_filePath);
            return false;
        }

        if (!VerifyPayloadChecksums(bytes, payload))
        {
            error = Fmt::FixedFormat("primary payload checksum mismatch at '{}'", payload.m_resolvedDataSource.m_filePath);
            return false;
        }

        return DeserializePrimaryPayload(bytes, type, object, error);
    }
} // namespace FE::IO
