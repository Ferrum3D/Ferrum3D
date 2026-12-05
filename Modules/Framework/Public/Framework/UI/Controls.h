#pragma once
#include <Framework/UI/Theme.h>
#include <cfloat>
#include <festd/span.h>

//! Reusable controls of the engine UI. The editor and the debug UI of games draw with them, so both share one look.
//! Controls follow ImGui conventions: IDs come from labels and the ID stack, and functions return true when the user
//! changed the value or pressed the control.
namespace FE::UI
{
    enum class ButtonKind : uint32_t
    {
        //! Ordinary actions.
        kSecondary,
        //! The main action of a section; at most one per section.
        kPrimary,
        //! Low-emphasis actions.
        kGhost,
        //! Destructive actions.
        kDanger,
    };


    bool Button(const char* label, ButtonKind kind = ButtonKind::kSecondary, const ImVec2& size = ImVec2(0.0f, 0.0f));

    //! @brief A square button showing one icon; toggled buttons show the accent color.
    bool IconButton(const char* icon, const char* tooltip = nullptr, bool isToggled = false);

    //! @brief An icon button with a label that toggles a flag, e.g. a filter of a list.
    bool ToggleButton(const char* label, bool* value, const char* tooltip = nullptr);

    //! @brief A checkbox whose unchecked box has a border, so it stands out from the frames around it.
    bool Checkbox(const char* label, bool* value);


    enum class Tone : uint32_t
    {
        kNeutral,
        kInfo,
        kWarning,
        kError,
        kSuccess,
    };


    //! @brief A small pill with a status or a count.
    void Badge(const char* text, Tone tone = Tone::kNeutral);

    //! @brief An icon and wrapped text in the color of a tone, e.g. a validation message.
    void Notice(Tone tone, const char* text);

    //! @brief A small uppercase caption above a group of controls.
    void Caption(const char* text);

    //! @brief A text field with a search icon.
    bool SearchField(const char* id, char* buffer, uint32_t bufferSize, const char* hint = "Search", float width = -FLT_MIN);

    //! @brief A combo box whose arrow blends into the frame; finish with ImGui::EndCombo when it returns true.
    bool BeginCombo(const char* id, const char* preview, ImGuiComboFlags flags = 0);

    //! @brief The collapsing header of a component, a service or a group of settings: icon and bold title.
    //! @return True when the section is open; the contents are not indented and need no closing call.
    bool BeginSection(const char* label, const char* icon = nullptr, ImU32 iconColor = Colors::kTextSecondary,
                      bool defaultOpen = true);


    //! @brief A tree row with a colored icon, e.g. an entity of the world hierarchy.
    //!
    //! Selected rows use the selection color while their window is focused and a dim one otherwise.
    //! @return True when the node is open; call ImGui::TreePop then, unless flags contain ImGuiTreeNodeFlags_NoTreePushOnOpen.
    bool TreeRow(const char* id, const char* icon, ImU32 iconColor, const char* label, ImGuiTreeNodeFlags flags,
                 ImU32 textColor = Colors::kText);

    //! @brief A selectable asset tile: a square preview with the type icon and a type-colored strip, and the name below.
    //! @return True when the tile was clicked.
    bool AssetTile(const char* id, const char* icon, ImU32 typeColor, const char* name, float width, bool isSelected);


    //! @brief Begin a two-column table of labels and value controls; call EndPropertyGrid when it returns true.
    bool BeginPropertyGrid(const char* id);
    void EndPropertyGrid();


    struct PropertyRowDesc final
    {
        const char* m_tooltip = nullptr;
        //! The value differs from its default: the label is marked and can show a reset button.
        bool m_isModified = false;
        bool m_canReset = false;
    };


    //! @brief Start a row of a property grid: draw the label, then leave the cursor in the value column.
    //!
    //! The label is the last item, so callers can attach context menus to it. The next item takes the full column width.
    //! @return True when the reset button of a modified value was pressed.
    bool PropertyRow(const char* label, const PropertyRowDesc& desc = {});

    //! @brief Start a row whose label is a tree node for nested values; the cursor stays in the label column.
    //! @return True when the node is open; call ImGui::TreePop then.
    bool PropertyTreeRow(const char* label, const PropertyRowDesc& desc = {}, ImGuiTreeNodeFlags flags = 0);


    struct NumberDesc final
    {
        //! Change per dragged pixel; Shift drags ten times faster and Alt ten times slower.
        float m_speed = 1.0f;
        //! Limits of the data type of the value, or null.
        const void* m_min = nullptr;
        const void* m_max = nullptr;
        //! printf format of the value without its units.
        const char* m_format = nullptr;
        //! Units shown after the value in a muted color, e.g. "m" or "K".
        const char* m_units = nullptr;
        ImGuiSliderFlags m_flags = ImGuiSliderFlags_None;
    };


    //! @brief Drag a number; the value is shown on the left and its units on the right. Ctrl+click or a double-click types.
    bool DragNumber(const char* id, ImGuiDataType dataType, void* value, const NumberDesc& desc);

    //! @brief A slider whose frame fills with the accent color up to the value.
    bool SliderNumber(const char* id, ImGuiDataType dataType, void* value, const NumberDesc& desc);

    bool SliderFloat(const char* id, float* value, float min, float max, const char* format = "%.3f", const char* units = nullptr,
                     ImGuiSliderFlags flags = ImGuiSliderFlags_None);
    bool SliderInt(const char* id, int32_t* value, int32_t min, int32_t max, const char* units = nullptr);

    //! @brief Components of a vector side by side; each has an axis tag that also drags the component.
    bool DragAxes(const char* id, ImGuiDataType dataType, void* values, uint32_t count, const NumberDesc& desc);

    //! @brief A color temperature slider whose track shows the black-body color, with a swatch that opens presets.
    //!
    //! The track spans the recommended range of 1500 K to 12000 K; typing accepts values between the limits.
    bool TemperatureSlider(const char* id, float* kelvin, float min, float max);

    //! @brief Approximate sRGB color of a black body.
    [[nodiscard]] ImU32 GetTemperatureColor(float kelvin);


    struct SegmentOption final
    {
        const char* m_label = nullptr;
        const char* m_icon = nullptr;
    };


    //! @brief All options of a small set side by side, with the active one raised.
    bool SegmentedControl(const char* id, uint32_t* current, festd::span<const SegmentOption> options);
} // namespace FE::UI
