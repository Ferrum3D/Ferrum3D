#pragma once
#include <Core/RTTI/EditorAttributes.h>
#include <Core/Utils/Icons.h>
#include <festd/vector.h>

namespace FE::UI
{
    //! @brief A TrueType or OpenType font file, as an asset.
    struct FE_META(Editor::Icon(FE_ICON_MD_FORMAT_FONT)) FontAsset final
    {
        FE_RTTI("04C6D14D-0335-4DE3-95DD-4222C900DD89");
        FE_RTTI_Reflect();
        FE_RTTI_Serialize();

        festd::vector<std::byte> m_data;
    };
} // namespace FE::UI
