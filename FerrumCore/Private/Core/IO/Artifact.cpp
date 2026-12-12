#include <Core/IO/Artifact.h>
#include <Core/IO/MemoryStream.h>
#include <Core/IO/StreamBase.h>
#include <Core/RTTI/Reflection.h>
#include <Core/Serialization/Document.h>
#include <Core/Serialization/Serialization.h>

namespace FE::IO
{
    namespace
    {
        //! Construct a decode failure using the caller's requested identity and exact metadata source.
        ArtifactDecodeResult Fail(const ArtifactResolutionContext& context, const ArtifactMetadataErrorCode code,
                                  const festd::string_view message)
        {
            ArtifactMetadataError error;
            error.m_code = code;
            error.m_assetId = context.m_assetId;
            error.m_source = context.m_metadataSource.m_filePath;
            error.m_message.assign(message.data(), message.size());
            return festd::unexpected(std::move(error));
        }


        //! True when a serialized payload override stays within the configured artifact-store root.
        bool IsSafeRelativeSource(const Path& source)
        {
            if (source.empty())
                return false;

            const festd::string_view sourceView = source;
            if (!PathView(sourceView).is_relative())
                return false;

            bool isSafe = true;
            TraversePath(sourceView, [&isSafe](const festd::string_view directory) {
                isSafe = PathView{ directory }.filename() != "..";
                return isSafe;
            });

            for (uint32_t index = 0; index < source.size(); ++index)
            {
                if (source.data()[index] == ':')
                    isSafe = false;
            }

            return isSafe;
        }


        //! Convert serialization-layer failures into the smaller artifact metadata error vocabulary.
        ArtifactMetadataErrorCode MapSerializationError(const Serialization::ResultCode result)
        {
            if (result == Serialization::ResultCode::kTypeMismatch)
                return ArtifactMetadataErrorCode::kUnsupportedSchema;

            return ArtifactMetadataErrorCode::kInvalidFormat;
        }
    } // namespace


    //! Process-owned development artifact-store configuration.
    struct ArtifactStore::Impl final
    {
        //! Absolute root prepended to deterministic metadata/data paths and safe relative payload overrides.
        Path m_assetDirectoryPath;
    };

    //! Active process-wide implementation, owned by Env initialization/shutdown.
    ArtifactStore::Impl* ArtifactStore::GImpl = nullptr;


    void ArtifactStore::Init()
    {
        FE_Assert(GImpl == nullptr, "Artifact Store already initialized");
        GImpl = Memory::DefaultNew<Impl>();
    }


    void ArtifactStore::Shutdown()
    {
        FE_Assert(GImpl != nullptr, "Artifact Store not initialized");
        Memory::DefaultDelete(GImpl);
        GImpl = nullptr;
    }


    ResolvedDataSource ArtifactStore::ResolveMeta(const AssetID assetID)
    {
        FE_PROFILER_ZONE();

        // Deterministic sharded metadata lookup: artifacts/metadata/<platform>/<2>/<2>/<asset-id>.meta.
        const auto idString = Str::ToLower<festd::fixed_string>(Fmt::FixedFormat("{}", assetID));
        Path relativePath("artifacts/metadata/pc");
        relativePath /= festd::string_view{ idString.data(), 2 };
        relativePath /= festd::string_view{ idString.data() + 2, 2 };
        Path fileName(idString);
        fileName.append(".meta");
        relativePath /= fileName;
        return ResolvedDataSource{ GImpl->m_assetDirectoryPath / relativePath };
    }


    ResolvedDataSource ArtifactStore::ResolveData(const ArtifactID artifactID)
    {
        FE_PROFILER_ZONE();

        // Immutable artifact-addressed payload lookup: artifacts/data/<2>/<2>/<artifact-id>.bin.
        const auto idString = Str::ToLower<festd::fixed_string>(Fmt::FixedFormat("{}", artifactID));
        Path relativePath("artifacts/data");
        relativePath /= festd::string_view{ idString.data(), 2 };
        relativePath /= festd::string_view{ idString.data() + 2, 2 };
        Path fileName(idString);
        fileName.append(".bin");
        relativePath /= fileName;
        return ResolvedDataSource{ GImpl->m_assetDirectoryPath / relativePath };
    }


    ArtifactDecodeResult ArtifactStore::Decode(const festd::span<const std::byte> bytes, const ArtifactResolutionContext& context)
    {
        FE_PROFILER_ZONE();

        // Decode stage: ArtifactStore, rather than AssetManager, owns selection and use of the metadata serialization format.
        ReadOnlyMemoryStream stream(bytes);
        ArtifactRecord result;
        const Serialization::ResultCode deserializeResult = Serialization::LoadDocument(stream, result);
        if (deserializeResult != Serialization::ResultCode::kSuccess)
        {
            const ArtifactMetadataErrorCode code = MapSerializationError(deserializeResult);
            return Fail(context, code, "metadata does not match the artifact schema");
        }

        // Identity/type stage: reject valid metadata that belongs to another request or cannot be constructed by this runtime.
        if (result.m_assetId != context.m_assetId)
            return Fail(context, ArtifactMetadataErrorCode::kIdentityMismatch, "asset does not match the requested asset");

        if (context.m_artifactId.IsValid() && result.m_artifactId != context.m_artifactId)
            return Fail(context, ArtifactMetadataErrorCode::kIdentityMismatch, "artifact does not match the requested artifact");

        if (Rtti::TypeRegistry::FindType(result.m_assetTypeId) == nullptr)
            return Fail(context, ArtifactMetadataErrorCode::kUnknownType, "asset type ID is not registered");

        // Layout stage: payload zero is the mandatory generic serialized-object payload.
        if (result.m_payloads.empty())
            return Fail(context, ArtifactMetadataErrorCode::kInvalidFormat, "payload zero is required");

        // Normalization stage: replace implicit artifact data paths and anchor safe overrides at the configured store root.
        for (ArtifactPayloadRecord& payload : result.m_payloads)
        {
            ResolvedDataSource& dataSource = payload.m_resolvedDataSource;
            if (dataSource.m_filePath.empty())
            {
                dataSource.m_filePath = ResolveData(result.m_artifactId).m_filePath;
            }
            else
            {
                if (!IsSafeRelativeSource(dataSource.m_filePath))
                    return Fail(context, ArtifactMetadataErrorCode::kInvalidFormat, "payload source must be store-relative");

                dataSource.m_filePath = GImpl->m_assetDirectoryPath / dataSource.m_filePath;
            }
        }

        return result;
    }


    void ArtifactStore::SetCatalogSource(const festd::string_view assetDirectoryPath)
    {
        FE_PROFILER_ZONE();

        if (assetDirectoryPath.empty())
            GImpl->m_assetDirectoryPath.clear();
        else
            GImpl->m_assetDirectoryPath = GetAbsolutePath(assetDirectoryPath);
    }


    festd::string_view ArtifactStore::GetCatalogSource()
    {
        if (GImpl == nullptr)
            return {};

        return GImpl->m_assetDirectoryPath;
    }


    AssetID ArtifactStore::ParseMetaPath(const festd::string_view normalizedPath)
    {
        if (GImpl == nullptr || GImpl->m_assetDirectoryPath.empty())
            return AssetID::kNull;

        const PathView path{ normalizedPath };
        if (path.extension() != ".meta")
            return AssetID::kNull;

        const festd::string_view stem = path.stem();
        const AssetID assetId = AssetID::Parse(festd::ascii_view{ stem.data(), stem.size() });
        if (!assetId.IsValid())
            return AssetID::kNull;

        // Only the sharded, canonically formatted location produced by ResolveMeta is a metadata file.
        const Path expectedPath = NormalizePath(ResolveMeta(assetId).m_filePath);
        if (festd::string_view{ expectedPath.data(), expectedPath.size() } != normalizedPath)
            return AssetID::kNull;

        return assetId;
    }
} // namespace FE::IO
