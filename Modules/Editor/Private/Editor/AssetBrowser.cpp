#include <Core/IO/AssetFile.h>
#include <Core/IO/FileStream.h>
#include <Core/Serialization/Document.h>
#include <Editor/AssetBrowser.h>
#include <Editor/Controls.h>
#include <Framework/UI/Controls.h>
#include <imgui.h>

namespace FE::Editor
{
    namespace
    {
        void AddEntry(festd::vector<AssetEntry>& entries, const IO::AssetID id, const Rtti::TypeID type,
                      const festd::string_view name, const IO::Path& path)
        {
            if (!id.IsValid())
                return;

            for (const auto& entry : entries)
            {
                if (entry.m_id == id)
                    return;
            }

            auto& entry = entries.emplace_back();
            entry.m_id = id;
            entry.m_type = type;
            entry.m_path = path;
            entry.m_name = name.empty() ? Fmt::Format("{}", id) : festd::string(name);
        }
    } // namespace


    void AssetBrowser::Refresh(const IO::Path& directory)
    {
        m_assets.clear();
        IO::Directory::TraverseRecursively(directory, "*.asset", [this](const IO::DirectoryEntry& entry) {
            IO::AssetFile file;
            const IO::Path path(entry.m_path);
            if (!IO::LoadAssetDefinition(path, file))
                return true;

            for (const auto& product : file.m_artifacts)
            {
                if (!product.m_isRemoved)
                {
                    AddEntry(m_assets,
                             product.m_assetId,
                             product.m_assetTypeId,
                             Fmt::Format("{} / {}", IO::PathView(path).stem(), product.m_name),
                             path);
                }
            }

            return true;
        });
        IO::Directory::TraverseRecursively(directory, "*.meta", [this](const IO::DirectoryEntry& entry) {
            const IO::Path path(entry.m_path);
            auto file = IO::FileStream::Open(path, IO::OpenMode::kReadOnly);
            if (!file)
                return true;

            IO::ArtifactRecord record;
            if (Serialization::LoadDocument(**file, record) == Serialization::ResultCode::kSuccess)
            {
                const auto* type = Rtti::TypeRegistry::FindType(record.m_assetTypeId);
                const festd::inline_string name = type ? GetDisplayName(*type) : festd::inline_string{};
                AddEntry(m_assets, record.m_assetId, record.m_assetTypeId, name, path);
            }

            return true;
        });
    }


    IO::AssetID AssetBrowser::Draw(const Rtti::TypeID activationType, const bool filterType)
    {
        IO::AssetID opened = IO::AssetID::kNull;
        UI::SearchField("##Filter", m_filter, sizeof(m_filter), "Filter assets");
        ImGui::Spacing();

        const float spacing = UI::Scaled(4.0f);
        const float minTileWidth = UI::Scaled(92.0f);
        const float available = ImGui::GetContentRegionAvail().x;
        const auto columns = static_cast<uint32_t>(Math::Max(1.0f, (available + spacing) / (minTileWidth + spacing)));
        const float tileWidth =
            Math::Max(minTileWidth, (available - spacing * static_cast<float>(columns - 1)) / static_cast<float>(columns));

        uint32_t column = 0;
        for (const AssetEntry& asset : m_assets)
        {
            const bool accepted = !activationType.IsValid() || asset.m_type == activationType;
            if (filterType && !accepted)
                continue;

            if (m_filter[0] && asset.m_name.find(m_filter) == asset.m_name.end())
                continue;

            if (column > 0)
                ImGui::SameLine(0.0f, spacing);

            ImGui::PushID(Fmt::FixedFormat("{}", asset.m_id).c_str());
            const auto* type = Rtti::TypeRegistry::FindType(asset.m_type);
            const festd::inline_string icon(GetIcon(type));
            UI::AssetTile("##Tile", icon.c_str(), GetIconColor(type), asset.m_name.c_str(), tileWidth, false);
            if (accepted && ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
                opened = asset.m_id;

            ImGui::SetItemTooltip("%s\n%s", asset.m_name.c_str(), asset.m_path.data());
            ImGui::PopID();
            column = (column + 1) % columns;
        }

        return opened;
    }


    IO::AssetID AssetBrowser::ReadAssetFile(const IO::Path& path, const Rtti::TypeID type)
    {
        IO::AssetFile file;
        if (!IO::LoadAssetDefinition(path, file))
            return IO::AssetID::kNull;

        for (const auto& product : file.m_artifacts)
        {
            if (!product.m_isRemoved && product.m_assetTypeId == type)
                return product.m_assetId;
        }

        return IO::AssetID::kNull;
    }
} // namespace FE::Editor
