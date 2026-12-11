#pragma once
#include <Core/RTTI/EditorAttributes.h>
#include <festd/span.h>
#include <imgui.h>

//! The visual language shared by the editor and the debug UI of games: color tokens, fonts and ImGui style metrics.
//! ImGuiPlatform applies the theme and applications load the fonts from their catalog, so every ImGui window of the engine
//! looks the same.
namespace FE::UI
{
    //! @brief Pack a 0xRRGGBB color and an opacity in ImGui's color layout.
    constexpr ImU32 MakeColor(const uint32_t rgb, const float alpha = 1.0f)
    {
        const auto a = static_cast<uint32_t>(alpha * 255.0f + 0.5f);
        return ((rgb >> 16) & 0xff) << IM_COL32_R_SHIFT | ((rgb >> 8) & 0xff) << IM_COL32_G_SHIFT
            | (rgb & 0xff) << IM_COL32_B_SHIFT | a << IM_COL32_A_SHIFT;
    }


    //! @brief The same color with another opacity.
    constexpr ImU32 WithAlpha(const ImU32 color, const float alpha)
    {
        const auto a = static_cast<uint32_t>(alpha * 255.0f + 0.5f);
        return (color & ~IM_COL32_A_MASK) | a << IM_COL32_A_SHIFT;
    }


    namespace Colors
    {
        // Surfaces, darkest to lightest.
        constexpr ImU32 kApp = MakeColor(0x0e0f11);
        constexpr ImU32 kTitle = MakeColor(0x141518);
        constexpr ImU32 kWindow = MakeColor(0x1a1b1e);
        //! Side wells: command lines, list wells and table headers.
        constexpr ImU32 kWindowAlt = MakeColor(0x16171a);
        //! Collapsing headers of components and services.
        constexpr ImU32 kHeader = MakeColor(0x232529);
        constexpr ImU32 kHeaderHovered = MakeColor(0x2a2c31);
        constexpr ImU32 kHeaderActive = MakeColor(0x313339);
        constexpr ImU32 kFrame = MakeColor(0x26282d);
        constexpr ImU32 kFrameHovered = MakeColor(0x2d2f35);
        constexpr ImU32 kFrameActive = MakeColor(0x33363d);
        constexpr ImU32 kButton = MakeColor(0x2c2e34);
        constexpr ImU32 kButtonHovered = MakeColor(0x35383f);
        constexpr ImU32 kButtonActive = MakeColor(0x3d4048);
        constexpr ImU32 kPopup = MakeColor(0x1f2024);
        constexpr ImU32 kTooltip = MakeColor(0x25272c);
        constexpr ImU32 kBorder = MakeColor(0x2a2c31);
        //! Borders of popups and floating windows.
        constexpr ImU32 kBorderStrong = MakeColor(0x383a41);
        constexpr ImU32 kSeparator = MakeColor(0x25272b);
        //! Indent guides of trees.
        constexpr ImU32 kGuide = MakeColor(0x2e3035);
        constexpr ImU32 kHover = MakeColor(0xffffff, 0.04f);
        constexpr ImU32 kCheckBorder = MakeColor(0x3b3e45);

        // Text, most to least prominent.
        constexpr ImU32 kText = MakeColor(0xd5d7dc);
        //! Property labels, inactive tabs and secondary text.
        constexpr ImU32 kTextSecondary = MakeColor(0x9a9fa9);
        //! Units, hints, captions and timestamps.
        constexpr ImU32 kTextMuted = MakeColor(0x6a707a);
        constexpr ImU32 kTextDisabled = MakeColor(0x4a4e56);
        //! Text drawn on light backgrounds, e.g. the track of the temperature slider.
        constexpr ImU32 kTextDark = MakeColor(0x15161a);

        // Accent and selection.
        constexpr ImU32 kAccent = MakeColor(0x4c8dff);
        constexpr ImU32 kAccentHovered = MakeColor(0x6aa0ff);
        constexpr ImU32 kAccentActive = MakeColor(0x3a78e8);
        constexpr ImU32 kAccentBackground = MakeColor(0x4c8dff, 0.16f);
        constexpr ImU32 kAccentFill = MakeColor(0x4c8dff, 0.30f);
        //! Selected rows of the focused window.
        constexpr ImU32 kSelection = MakeColor(0x264577);
        //! Selected rows of an unfocused window.
        constexpr ImU32 kSelectionDim = MakeColor(0x2c2f35);

        // Axes and states.
        constexpr ImU32 kAxisX = MakeColor(0xe5484d);
        constexpr ImU32 kAxisY = MakeColor(0x58b14a);
        constexpr ImU32 kAxisZ = MakeColor(0x3f83f0);
        constexpr ImU32 kAxisW = MakeColor(0xa07ee0);
        constexpr ImU32 kWarning = MakeColor(0xe9a23b);
        constexpr ImU32 kError = MakeColor(0xef5b5b);
        constexpr ImU32 kSuccess = MakeColor(0x4fb478);
        constexpr ImU32 kGizmoHot = MakeColor(0xf5d142);
    } // namespace Colors


    enum class Font : uint32_t
    {
        //! Inter Regular: body text, values and menus.
        kRegular,
        //! Inter SemiBold: headers and captions.
        kSemiBold,
        //! JetBrains Mono: the console, identifiers and paths.
        kMono,
        kCount,
    };


    //! Font sizes at 100% scale, in pixels.
    namespace FontSize
    {
        constexpr float kBody = 15.0f;
        constexpr float kLabel = 15.0f;
        constexpr float kSmall = 13.0f;
        constexpr float kCaption = 13.0f;
        constexpr float kTitle = 17.0f;
        constexpr float kMono = 14.0f;
    } // namespace FontSize


    //! @brief TrueType data of the UI fonts. A font without data falls back to the ImGui default font.
    struct FontSources final
    {
        //! Indexed by Font.
        festd::span<const std::byte> m_fonts[festd::to_underlying(Font::kCount)];

        //! Merged into every font.
        festd::span<const std::byte> m_icons;
    };


    //! @brief Load the UI fonts with the icon font merged into each; the atlas keeps copies of their data.
    void LoadFonts(const FontSources& sources);

    //! @brief Apply the palette and metrics at a content scale.
    void ApplyTheme(float scale);

    //! @brief Re-apply the theme when the content scale of the main viewport changed; call between ImGui frames.
    void UpdateTheme();

    //! @brief Content scale the theme metrics were applied at.
    [[nodiscard]] float GetScale();

    //! @brief A size in pixels at 100% scale, at the current scale.
    [[nodiscard]] inline float Scaled(const float pixels)
    {
        return pixels * GetScale();
    }

    [[nodiscard]] ImFont* GetFont(Font font);

    //! @brief Color of an icon with a semantic tint.
    [[nodiscard]] ImU32 GetTintColor(Editor::IconTint tint);


    //! @brief Use a font, and optionally another size at 100% scale, until the end of the scope.
    struct FontScope final
    {
        explicit FontScope(Font font, float size = 0.0f);
        ~FontScope();

        FontScope(const FontScope&) = delete;
        FontScope& operator=(const FontScope&) = delete;
    };
} // namespace FE::UI
