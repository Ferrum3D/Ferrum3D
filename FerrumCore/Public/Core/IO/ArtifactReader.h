#pragma once
#include <Core/IO/Artifact.h>

namespace FE::IO
{
    //! @brief Read and decode the metadata of an asset in a catalog, without the asset manager; payload sources resolve within
    //! that catalog.
    //!
    //! Tools read the artifacts of other assets with it, e.g. the asset builder reads the build dependencies of a product. The
    //! read blocks the calling fiber or thread on the asynchronous I/O layer.
    ArtifactDecodeResult ReadArtifactRecord(festd::string_view catalogRoot, AssetID assetId);

    //! @brief Read the primary payload of an artifact, verify its checksums and deserialize it into a constructed object of the
    //! artifact's asset type, without the asset manager and its residency.
    //!
    //! The read blocks the calling fiber or thread on the asynchronous I/O layer.
    //!
    //! @return False with the reason in error.
    bool ReadArtifactObject(const ArtifactRecord& record, const Rtti::Type& type, void* object, festd::inline_string& error);


    template<class T>
    bool ReadArtifactObject(const ArtifactRecord& record, T& object, festd::inline_string& error)
    {
        return ReadArtifactObject(record, Rtti::GetType<T>(), &object, error);
    }
} // namespace FE::IO
