#include <Core/IO/BaseIO.h>
#include <Core/Strings/Format.h>
#include <Framework/UI/Theme.h>
#include <iterator>

namespace FE::UI
{
    namespace
    {
        struct FontFile final
        {
            const char* m_directory;
            const char* m_name;
        };


        constexpr FontFile kIconFont{ "nerd-fonts", "SymbolsNerdFontMono-Regular.ttf" };
        constexpr FontFile kFontFiles[] = {
            { "inter", "Inter-Regular.ttf" },
            { "inter", "Inter-SemiBold.ttf" },
            { "jetbrains-mono", "JetBrainsMono-Regular.ttf" },
        };

        static_assert(std::size(kFontFiles) == festd::to_underlying(Font::kCount));

        //! Codicons and the private use area, then the Material Design icons above U+FFFF.
        constexpr ImWchar kIconRanges[] = { 0xe000, 0xf8ff, 0xf0000, 0xf2000, 0 };

        //! Icons are drawn slightly larger than the text, centered in a cell wider than a letter.
        constexpr float kIconSizeScale = 14.0f / 13.0f;
        constexpr float kIconCellWidth = 16.0f;

        ImFont* GFonts[festd::to_underlying(Font::kCount)] = {};
        float GScale = 0.0f;


        //! Games and the editor run next to a copy of the fonts; a development build falls back to the repository.
        festd::fixed_string FindFontFile(const FontFile& file)
        {
            const festd::fixed_string local = Fmt::FixedFormat("Editor/Fonts/{}", file.m_name);
            if (IO::File::Exists(local))
                return local;

            const festd::fixed_string repository =
                Fmt::FixedFormat("{}/{}/{}", FE_UI_THIRD_PARTY_DIRECTORY, file.m_directory, file.m_name);
            if (IO::File::Exists(repository))
                return repository;

            return {};
        }


        void MergeIcons(ImFontAtlas& atlas)
        {
            const festd::fixed_string path = FindFontFile(kIconFont);
            if (path.empty())
                return;

            ImFontConfig config;
            config.MergeMode = true;
            config.PixelSnapH = true;
            config.ExtraSizeScale = kIconSizeScale;
            config.GlyphMinAdvanceX = kIconCellWidth;
            config.GlyphOffset = ImVec2(0.0f, 1.0f);
            atlas.AddFontFromFileTTF(path.c_str(), FontSize::kBody, &config, kIconRanges);
        }


        ImFont* LoadFont(ImFontAtlas& atlas, const FontFile& file)
        {
            const festd::fixed_string path = FindFontFile(file);
            ImFontConfig config;
            ImFont* font = nullptr;
            if (!path.empty())
                font = atlas.AddFontFromFileTTF(path.c_str(), FontSize::kBody, &config);

            if (font == nullptr)
                font = atlas.AddFontDefaultVector(&config);

            MergeIcons(atlas);
            return font;
        }


        ImVec4 ToVec4(const ImU32 color)
        {
            return ImGui::ColorConvertU32ToFloat4(color);
        }


        void ApplyMetrics(ImGuiStyle& style)
        {
            style.FontSizeBase = FontSize::kBody;
            style.Alpha = 1.0f;
            style.DisabledAlpha = 0.45f;
            style.WindowPadding = ImVec2(8.0f, 8.0f);
            style.FramePadding = ImVec2(6.0f, 3.5f);
            style.ItemSpacing = ImVec2(6.0f, 4.0f);
            style.ItemInnerSpacing = ImVec2(4.0f, 4.0f);
            style.CellPadding = ImVec2(6.0f, 3.0f);
            style.IndentSpacing = 14.0f;
            style.ScrollbarSize = 10.0f;
            style.GrabMinSize = 8.0f;

            // Docked windows have square corners; floating windows, popups and tooltips are rounded.
            style.WindowRounding = 6.0f;
            style.ChildRounding = 0.0f;
            style.FrameRounding = 3.0f;
            style.PopupRounding = 6.0f;
            style.ScrollbarRounding = 5.0f;
            style.GrabRounding = 3.0f;
            style.TabRounding = 4.0f;

            style.WindowBorderSize = 1.0f;
            style.ChildBorderSize = 1.0f;
            style.PopupBorderSize = 1.0f;
            style.FrameBorderSize = 0.0f;
            style.TabBorderSize = 0.0f;
            style.TabBarBorderSize = 0.0f;
            style.TabBarOverlineSize = 2.0f;
            style.DockingSeparatorSize = 3.0f;
            style.SeparatorTextBorderSize = 1.0f;
            style.TreeLinesFlags = ImGuiTreeNodeFlags_DrawLinesToNodes;
            style.TreeLinesSize = 1.0f;

            style.WindowTitleAlign = ImVec2(0.0f, 0.5f);
            style.WindowMenuButtonPosition = ImGuiDir_Right;
            style.ColorButtonPosition = ImGuiDir_Left;
            style.SelectableTextAlign = ImVec2(0.0f, 0.5f);
        }


        void ApplyColors(ImGuiStyle& style)
        {
            ImVec4* colors = style.Colors;
            const ImVec4 transparent(0.0f, 0.0f, 0.0f, 0.0f);

            colors[ImGuiCol_Text] = ToVec4(Colors::kText);
            colors[ImGuiCol_TextDisabled] = ToVec4(Colors::kTextMuted);
            colors[ImGuiCol_WindowBg] = ToVec4(Colors::kWindow);
            colors[ImGuiCol_ChildBg] = transparent;
            colors[ImGuiCol_PopupBg] = ToVec4(Colors::kPopup);
            colors[ImGuiCol_Border] = ToVec4(Colors::kBorderStrong);
            colors[ImGuiCol_BorderShadow] = transparent;
            colors[ImGuiCol_FrameBg] = ToVec4(Colors::kFrame);
            colors[ImGuiCol_FrameBgHovered] = ToVec4(Colors::kFrameHovered);
            colors[ImGuiCol_FrameBgActive] = ToVec4(Colors::kFrameActive);
            colors[ImGuiCol_TitleBg] = ToVec4(Colors::kTitle);
            colors[ImGuiCol_TitleBgActive] = ToVec4(Colors::kTitle);
            colors[ImGuiCol_TitleBgCollapsed] = ToVec4(Colors::kTitle);
            colors[ImGuiCol_MenuBarBg] = ToVec4(Colors::kTitle);
            colors[ImGuiCol_ScrollbarBg] = transparent;
            colors[ImGuiCol_ScrollbarGrab] = ToVec4(MakeColor(0x33353b));
            colors[ImGuiCol_ScrollbarGrabHovered] = ToVec4(MakeColor(0x45484f));
            colors[ImGuiCol_ScrollbarGrabActive] = ToVec4(MakeColor(0x54575f));
            colors[ImGuiCol_CheckMark] = ToVec4(MakeColor(0xffffff));
            colors[ImGuiCol_CheckboxSelectedBg] = ToVec4(Colors::kAccentActive);
            colors[ImGuiCol_SliderGrab] = ToVec4(Colors::kAccent);
            colors[ImGuiCol_SliderGrabActive] = ToVec4(Colors::kAccentActive);
            colors[ImGuiCol_Button] = ToVec4(Colors::kButton);
            colors[ImGuiCol_ButtonHovered] = ToVec4(Colors::kButtonHovered);
            colors[ImGuiCol_ButtonActive] = ToVec4(Colors::kButtonActive);

            // Selectable rows; component headers are drawn by UI::BeginSection with their own colors.
            colors[ImGuiCol_Header] = ToVec4(Colors::kSelection);
            colors[ImGuiCol_HeaderHovered] = ToVec4(Colors::kHover);
            colors[ImGuiCol_HeaderActive] = ToVec4(Colors::kSelection);
            colors[ImGuiCol_Separator] = ToVec4(Colors::kSeparator);
            colors[ImGuiCol_SeparatorHovered] = ToVec4(Colors::kAccentActive);
            colors[ImGuiCol_SeparatorActive] = ToVec4(Colors::kAccent);
            colors[ImGuiCol_ResizeGrip] = ToVec4(WithAlpha(Colors::kTextDisabled, 0.5f));
            colors[ImGuiCol_ResizeGripHovered] = ToVec4(Colors::kAccentActive);
            colors[ImGuiCol_ResizeGripActive] = ToVec4(Colors::kAccent);
            colors[ImGuiCol_InputTextCursor] = ToVec4(Colors::kText);

            colors[ImGuiCol_Tab] = ToVec4(Colors::kTitle);
            colors[ImGuiCol_TabHovered] = ToVec4(MakeColor(0x1d1e22));
            colors[ImGuiCol_TabSelected] = ToVec4(Colors::kWindow);
            colors[ImGuiCol_TabSelectedOverline] = ToVec4(Colors::kAccent);
            colors[ImGuiCol_TabDimmed] = ToVec4(Colors::kTitle);
            colors[ImGuiCol_TabDimmedSelected] = ToVec4(Colors::kWindow);
            colors[ImGuiCol_TabDimmedSelectedOverline] = ToVec4(Colors::kTextDisabled);
            colors[ImGuiCol_DockingPreview] = ToVec4(WithAlpha(Colors::kAccent, 0.7f));
            colors[ImGuiCol_DockingEmptyBg] = ToVec4(Colors::kApp);

            colors[ImGuiCol_PlotLines] = ToVec4(Colors::kAccent);
            colors[ImGuiCol_PlotLinesHovered] = ToVec4(Colors::kAccentHovered);
            colors[ImGuiCol_PlotHistogram] = ToVec4(Colors::kAccent);
            colors[ImGuiCol_PlotHistogramHovered] = ToVec4(Colors::kAccentHovered);

            colors[ImGuiCol_TableHeaderBg] = ToVec4(Colors::kWindowAlt);
            colors[ImGuiCol_TableBorderStrong] = ToVec4(Colors::kBorder);
            colors[ImGuiCol_TableBorderLight] = ToVec4(Colors::kSeparator);
            colors[ImGuiCol_TableRowBg] = transparent;
            colors[ImGuiCol_TableRowBgAlt] = ToVec4(MakeColor(0xffffff, 0.018f));

            colors[ImGuiCol_TextLink] = ToVec4(Colors::kAccentHovered);
            colors[ImGuiCol_TextSelectedBg] = ToVec4(WithAlpha(Colors::kAccent, 0.35f));
            colors[ImGuiCol_TreeLines] = ToVec4(Colors::kGuide);
            colors[ImGuiCol_DragDropTarget] = ToVec4(Colors::kAccent);
            colors[ImGuiCol_DragDropTargetBg] = ToVec4(Colors::kAccentBackground);
            colors[ImGuiCol_UnsavedMarker] = ToVec4(Colors::kTextSecondary);
            colors[ImGuiCol_NavCursor] = ToVec4(Colors::kAccent);
            colors[ImGuiCol_NavWindowingHighlight] = ToVec4(WithAlpha(Colors::kText, 0.7f));
            colors[ImGuiCol_NavWindowingDimBg] = ToVec4(MakeColor(0x000000, 0.45f));
            colors[ImGuiCol_ModalWindowDimBg] = ToVec4(MakeColor(0x000000, 0.45f));
        }
    } // namespace


    void LoadFonts()
    {
        ImFontAtlas& atlas = *ImGui::GetIO().Fonts;
        for (uint32_t index = 0; index < std::size(kFontFiles); ++index)
            GFonts[index] = LoadFont(atlas, kFontFiles[index]);

        ImGui::GetIO().FontDefault = GFonts[festd::to_underlying(Font::kRegular)];
    }


    void ApplyTheme(const float scale)
    {
        GScale = scale;

        ImGuiStyle& style = ImGui::GetStyle();
        style = ImGuiStyle{};
        ApplyMetrics(style);
        ApplyColors(style);
        style.ScaleAllSizes(scale);
        style.FontScaleDpi = scale;
    }


    void UpdateTheme()
    {
        const float dpiScale = ImGui::GetMainViewport()->DpiScale;
        const float scale = dpiScale > 0.0f ? dpiScale : 1.0f;
        if (scale != GScale)
            ApplyTheme(scale);
    }


    float GetScale()
    {
        return GScale > 0.0f ? GScale : 1.0f;
    }


    ImFont* GetFont(const Font font)
    {
        return GFonts[festd::to_underlying(font)];
    }


    ImU32 GetTintColor(const Editor::IconTint tint)
    {
        switch (tint)
        {
        case Editor::IconTint::kLight:
            return MakeColor(0xe9c46a);
        case Editor::IconTint::kCamera:
            return MakeColor(0x7fc4e8);
        case Editor::IconTint::kPhysics:
            return MakeColor(0x7fc77f);
        case Editor::IconTint::kMesh:
            return MakeColor(0x6fb3d2);
        case Editor::IconTint::kTexture:
            return MakeColor(0xd2a76f);
        case Editor::IconTint::kMaterial:
            return MakeColor(0x7fc77f);
        case Editor::IconTint::kWorld:
            return MakeColor(0x4fb478);
        case Editor::IconTint::kInput:
            return MakeColor(0x9aa7b8);
        case Editor::IconTint::kScript:
            return MakeColor(0xe0c060);
        case Editor::IconTint::kDefault:
            break;
        }

        return Colors::kTextSecondary;
    }


    FontScope::FontScope(const Font font, const float size)
    {
        ImGui::PushFont(GetFont(font), size);
    }


    FontScope::~FontScope()
    {
        ImGui::PopFont();
    }
} // namespace FE::UI
