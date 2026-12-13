#include <AssetBuilder/PipelineInternal.h>
#include <Core/IO/ArtifactReader.h>
#include <Core/IO/FileStream.h>
#include <Core/Logging/Logger.h>

namespace FE::AssetBuilder
{
    namespace
    {
        void DestroyObject(const Rtti::Type& type, void* object)
        {
            if (type.m_destructor)
                type.m_destructor(object);

            Memory::DefaultFree(object);
        }
    } // namespace


    DependencyCache::~DependencyCache()
    {
        for (const auto& [artifactId, entry] : m_entries)
            DestroyObject(*entry.m_type, entry.m_object);
    }


    const void* DependencyCache::Read(const IO::ArtifactRecord& record, const Rtti::Type& type)
    {
        {
            std::lock_guard lock{ m_lock };
            const auto iter = m_entries.find(record.m_artifactId);
            if (iter != m_entries.end() && iter->second.m_type == &type)
                return iter->second.m_object;
        }

        if (type.m_defaultConstructor == nullptr)
        {
            Logger::LogError("Dependency {} of type {} cannot be constructed", record.m_assetId, type.m_qualifiedName);
            return nullptr;
        }

        // Builds that miss at the same time read the artifact twice and keep the first object; reading outside the lock lets
        // other dependencies load meanwhile.
        void* object = Memory::DefaultAllocate(type.m_size, type.m_alignment);
        type.m_defaultConstructor(object);

        festd::inline_string error;
        if (!IO::ReadArtifactObject(record, type, object, error))
        {
            Logger::LogError("Failed to read dependency {}: {}", record.m_assetId, error);
            DestroyObject(type, object);
            return nullptr;
        }

        std::lock_guard lock{ m_lock };
        const auto [iter, isInserted] = m_entries.insert({ record.m_artifactId, Entry{ &type, object } });
        if (!isInserted)
        {
            DestroyObject(type, object);
            if (iter->second.m_type != &type)
            {
                Logger::LogError("Dependency {} is read as both {} and {}",
                                 record.m_assetId,
                                 iter->second.m_type->m_qualifiedName,
                                 type.m_qualifiedName);
                return nullptr;
            }
        }

        return iter->second.m_object;
    }


    namespace Internal
    {
        bool ReadFile(const IO::Path& path, festd::vector<std::byte>& bytes)
        {
            auto fileResult = IO::FileStream::Open(path, IO::OpenMode::kReadOnly);
            if (!fileResult)
                return false;

            const Rc<IO::FileStream> stream = *fileResult;
            const size_t size = stream->Length();
            if (size > Constants::kMaxU32)
                return false;

            bytes.resize(static_cast<uint32_t>(size));
            return stream->ReadToBuffer(bytes.data(), bytes.size()) == size;
        }


        bool AppendLogicalInput(festd::vector<std::byte>& result, const festd::span<const std::byte> bytes)
        {
            const uint32_t oldSize = result.size();
            if (oldSize > Constants::kMaxU32 - sizeof(uint64_t) || bytes.size() > Constants::kMaxU32 - oldSize - sizeof(uint64_t))
                return false;

            const uint64_t byteSize = bytes.size();
            result.resize(oldSize + sizeof(byteSize) + bytes.size());
            memcpy(result.data() + oldSize, &byteSize, sizeof(byteSize));
            memcpy(result.data() + oldSize + sizeof(byteSize), bytes.data(), bytes.size());
            return true;
        }


        bool ReadLogicalInput(const festd::span<const std::byte> data, uint32_t& offset, festd::string_view& result)
        {
            uint64_t size = 0;
            if (offset + sizeof(size) > data.size())
                return false;

            memcpy(&size, data.data() + offset, sizeof(size));
            offset += sizeof(size);
            if (size > data.size() - offset)
                return false;

            result = festd::string_view{ reinterpret_cast<const char*>(data.data() + offset), static_cast<uint32_t>(size) };
            offset += static_cast<uint32_t>(size);
            return true;
        }


        bool ReadDirectoryInputs(const IO::Path& directory, const festd::span<const festd::string> extensions,
                                 festd::vector<std::byte>& result)
        {
            const auto hasExtension = [extensions](const festd::string_view path) {
                if (extensions.empty())
                    return true;

                const festd::string_view extension = IO::PathView{ path }.extension();
                for (const festd::string& candidate : extensions)
                {
                    if (festd::string_view{ candidate } == extension)
                        return true;
                }

                return false;
            };

            // Relative paths are cut from the traversed paths, which are normalized.
            const IO::Path root = IO::NormalizePath(directory);
            if (!IO::Directory::Exists(root))
            {
                Logger::LogError("Input directory '{}' does not exist", root);
                return false;
            }

            festd::vector<IO::Path> files;
            const IO::ResultCode traversal = IO::Directory::TraverseRecursively(root, [&files](const IO::DirectoryEntry& entry) {
                if (!Bit::AnySet(entry.m_attributes, IO::FileAttributeFlags::kDirectory))
                    files.push_back(IO::NormalizePath(festd::string_view{ entry.m_path }));

                return true;
            });

            if (traversal != IO::ResultCode::kSuccess)
            {
                Logger::LogError("Failed to list input directory '{}': {}", root, IO::GetResultDesc(traversal));
                return false;
            }

            // Sorting makes the inputs, and therefore the build key and artifact, independent of the traversal order.
            eastl::sort(files.begin(), files.end(), [](const IO::Path& lhs, const IO::Path& rhs) {
                return festd::string_view{ lhs.data(), lhs.size() } < festd::string_view{ rhs.data(), rhs.size() };
            });

            for (const IO::Path& file : files)
            {
                const festd::string_view path{ file.data(), file.size() };
                if (!hasExtension(path))
                    continue;

                const festd::string_view relativePath = path.substr_ascii(root.size() + 1);
                festd::vector<std::byte> contents;
                if (!ReadFile(file, contents))
                {
                    Logger::LogError("Failed to read source '{}'", file);
                    return false;
                }

                // Checkouts differ in line endings; normalizing them makes the inputs the same on every machine.
                contents.erase(eastl::remove(contents.begin(), contents.end(), std::byte{ '\r' }), contents.end());

                const auto* pathBytes = reinterpret_cast<const std::byte*>(relativePath.data());
                if (!AppendLogicalInput(result, festd::span{ pathBytes, relativePath.size() })
                    || !AppendLogicalInput(result, contents))
                {
                    return false;
                }
            }

            return true;
        }


        bool PathsHaveEqualPrefix(const festd::string_view lhs, const festd::string_view rhs)
        {
            if (lhs.size() < rhs.size())
                return false;

            for (uint32_t index = 0; index < rhs.size(); ++index)
            {
                if (ASCII::ToLower(lhs.byte_at(index)) != ASCII::ToLower(rhs.byte_at(index)))
                    return false;
            }

            return true;
        }


        bool MakeSourceReference(const IO::Path& sourceRoot, const IO::Path& sourcePath, IO::Path& result)
        {
            const festd::string_view root = sourceRoot;
            const festd::string_view source = sourcePath;
            if (root.empty() || source.size() <= root.size() || !PathsHaveEqualPrefix(source, root))
                return false;

            uint32_t relativeOffset = root.size();
            if (!PathParser::IsPathSeparator(root.byte_at(root.size() - 1)))
            {
                if (!PathParser::IsPathSeparator(source.byte_at(relativeOffset)))
                    return false;
                ++relativeOffset;
            }

            result = source.substr(relativeOffset);
            return !result.empty();
        }


        bool FindSourceRoot(const IO::Path& sourcePath, IO::Path& result)
        {
            result.clear();
            const IO::Path directory = IO::NormalizePath(IO::PathView(sourcePath).parent_directory());
            IO::TraversePathUpwards(directory, [&result](const festd::string_view candidate) {
                if (!IO::File::Exists(IO::Path{ candidate } / kSourceDepotRootMarker))
                    return true;

                result = candidate;
                return false;
            });

            if (!result.empty())
                return true;

            Logger::LogError("Source '{}' is not inside a depot marked by '{}'", sourcePath, kSourceDepotRootMarker);
            return false;
        }


        bool ResolveSourceReference(const IO::Path& sourceRoot, const IO::Path& reference, IO::Path& result)
        {
            if (reference.empty() || IO::PathView(reference).is_absolute())
            {
                Logger::LogError("Source reference '{}' must be relative to the source depot root", reference);
                return false;
            }

            result = IO::NormalizePath(sourceRoot / reference);
            IO::Path verifiedReference;
            if (MakeSourceReference(sourceRoot, result, verifiedReference))
                return true;

            Logger::LogError("Source reference '{}' escapes depot root '{}'", reference, sourceRoot);
            return false;
        }


        IO::AssetID GenerateAssetId()
        {
            return Uuid::Random();
        }


        const AssetFileArtifact* FindPreviousArtifact(const AssetFile* previous, const festd::string_view productKey,
                                                      const festd::string_view legacyName, const Rtti::TypeID typeId)
        {
            if (previous == nullptr)
                return nullptr;

            for (const AssetFileArtifact& artifact : previous->m_artifacts)
            {
                const bool productKeyMatches = artifact.m_productKey == productKey;
                const bool legacyNameMatches = artifact.m_productKey.empty() && artifact.m_name == legacyName;
                if ((productKeyMatches || legacyNameMatches) && artifact.m_assetTypeId == typeId)
                    return &artifact;
            }

            return nullptr;
        }


        bool InitializeArtifact(AssetFileArtifact& artifact, const AssetFile* previous, const festd::string_view productKey,
                                const festd::string_view name, const Rtti::TypeID typeId)
        {
            artifact.m_productKey = productKey;
            artifact.m_name = name;
            artifact.m_assetTypeId = typeId;
            if (const AssetFileArtifact* oldArtifact = FindPreviousArtifact(previous, productKey, name, typeId))
            {
                artifact.m_assetId = oldArtifact->m_assetId;
                artifact.m_buildSettings = oldArtifact->m_buildSettings;
            }
            else
            {
                artifact.m_assetId = GenerateAssetId();
            }

            if (artifact.m_assetId.IsValid())
                return true;

            Logger::LogError("Failed to generate an asset ID for product '{}'", name);
            return false;
        }


        bool HasArtifact(const AssetFile& assetFile, const festd::string_view productKey, const Rtti::TypeID typeId)
        {
            for (const AssetFileArtifact& artifact : assetFile.m_artifacts)
            {
                if (artifact.m_productKey == productKey && artifact.m_assetTypeId == typeId)
                    return true;
            }

            return false;
        }


        void AppendRemovedArtifacts(AssetFile& assetFile, const AssetFile* previous)
        {
            if (previous == nullptr)
                return;

            for (const AssetFileArtifact& oldArtifact : previous->m_artifacts)
            {
                bool wasRediscovered = false;
                for (const AssetFileArtifact& artifact : assetFile.m_artifacts)
                    wasRediscovered |= artifact.m_assetId == oldArtifact.m_assetId;
                if (wasRediscovered)
                    continue;

                AssetFileArtifact& removedArtifact = assetFile.m_artifacts.emplace_back(oldArtifact);
                removedArtifact.m_dependencies.clear();
                removedArtifact.m_isRemoved = true;
            }
        }


        void AddDependency(AssetFileArtifact& artifact, const AssetFileArtifact& dependency)
        {
            AssetFileDependency& result = artifact.m_dependencies.emplace_back();
            result.m_assetId = dependency.m_assetId;
            result.m_expectedTypeId = dependency.m_assetTypeId;
        }


        bool LoadPreviousAssetFile(const IO::Path& path, AssetFile& previous, const AssetFile*& previousPtr)
        {
            previousPtr = nullptr;
            if (!IO::File::Exists(path))
                return true;

            if (!LoadAssetFile(path, previous))
            {
                Logger::LogError("Failed to read existing asset file '{}'", path);
                return false;
            }

            previousPtr = &previous;
            return true;
        }
    } // namespace Internal
} // namespace FE::AssetBuilder
