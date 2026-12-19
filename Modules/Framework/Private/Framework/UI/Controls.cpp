#include <Core/Math/Color.h>
#include <Core/Math/Colorimetry.h>
#include <Core/Strings/Format.h>
#include <Core/Utils/Icons.h>
#include <Framework/UI/Controls.h>
#include <cmath>
#include <cstdio>
#include <imgui_internal.h>

namespace FE::UI
{
    namespace
    {
        constexpr ImU32 kTransparent = IM_COL32(0, 0, 0, 0);
        constexpr ImU32 kWhite = MakeColor(0xffffff);
        constexpr ImU32 kIconButtonHovered = MakeColor(0xffffff, 0.07f);
        constexpr ImU32 kIconButtonActive = MakeColor(0xffffff, 0.11f);
        constexpr ImU32 kAxisTag = MakeColor(0x212328);
        constexpr ImU32 kTilePreview = MakeColor(0x111214);
        constexpr ImU32 kAxisColors[] = { Colors::kAxisX, Colors::kAxisY, Colors::kAxisZ, Colors::kAxisW };
        constexpr const char* kAxisNames[] = { "X", "Y", "Z", "W" };

        constexpr float kIconButtonSize = 22.0f;
        constexpr float kSectionHeight = 26.0f;
        constexpr float kRowHeight = 22.0f;
        constexpr float kAxisTagWidth = 16.0f;
        constexpr float kModifiedBarWidth = 2.0f;
        constexpr float kLabelIndent = 6.0f;
        constexpr float kSwatchWidth = 26.0f;

        constexpr float kSoftMinTemperature = 1500.0f;
        constexpr float kSoftMaxTemperature = 12000.0f;
        constexpr uint32_t kTemperatureSegments = 20;


        struct TemperaturePreset final
        {
            float m_kelvin;
            const char* m_label;
        };


        constexpr TemperaturePreset kTemperaturePresets[] = {
            { 1900.0f, "Candle flame" },       { 2700.0f, "Incandescent" },
            { 3200.0f, "Halogen / tungsten" }, { 4000.0f, "Cool white LED" },
            { 5000.0f, "Horizon daylight" },   { 5600.0f, "Noon sun" },
            { 6500.0f, "Overcast (D65)" },     { 8000.0f, "Shade" },
            { 10000.0f, "Clear blue sky" },
        };


        //! Colors from the theme go through ImGui, which applies the opacity of disabled items.
        ImU32 Themed(const ImU32 color)
        {
            return ImGui::GetColorU32(color);
        }


        double ReadNumber(const ImGuiDataType dataType, const void* value)
        {
            switch (dataType)
            {
            case ImGuiDataType_S8:
                return *static_cast<const int8_t*>(value);
            case ImGuiDataType_U8:
                return *static_cast<const uint8_t*>(value);
            case ImGuiDataType_S16:
                return *static_cast<const int16_t*>(value);
            case ImGuiDataType_U16:
                return *static_cast<const uint16_t*>(value);
            case ImGuiDataType_S32:
                return *static_cast<const int32_t*>(value);
            case ImGuiDataType_U32:
                return *static_cast<const uint32_t*>(value);
            case ImGuiDataType_S64:
                return static_cast<double>(*static_cast<const int64_t*>(value));
            case ImGuiDataType_U64:
                return static_cast<double>(*static_cast<const uint64_t*>(value));
            case ImGuiDataType_Float:
                return *static_cast<const float*>(value);
            case ImGuiDataType_Double:
                return *static_cast<const double*>(value);
            default:
                return 0.0;
            }
        }


        template<class T>
        void Store(void* value, const double number)
        {
            *static_cast<T*>(value) = static_cast<T>(number);
        }


        void WriteNumber(const ImGuiDataType dataType, void* value, const double number)
        {
            switch (dataType)
            {
            case ImGuiDataType_S8:
                return Store<int8_t>(value, number);
            case ImGuiDataType_U8:
                return Store<uint8_t>(value, number);
            case ImGuiDataType_S16:
                return Store<int16_t>(value, number);
            case ImGuiDataType_U16:
                return Store<uint16_t>(value, number);
            case ImGuiDataType_S32:
                return Store<int32_t>(value, number);
            case ImGuiDataType_U32:
                return Store<uint32_t>(value, number);
            case ImGuiDataType_S64:
                return Store<int64_t>(value, number);
            case ImGuiDataType_U64:
                return Store<uint64_t>(value, number);
            case ImGuiDataType_Float:
                return Store<float>(value, number);
            case ImGuiDataType_Double:
                return Store<double>(value, number);
            default:
                return;
            }
        }


        bool IsFloat(const ImGuiDataType dataType)
        {
            return dataType == ImGuiDataType_Float || dataType == ImGuiDataType_Double;
        }


        //! The hovered ID of the previous frame lets a control draw its background before submitting its items.
        bool WasHovered(const ImGuiID id)
        {
            const ImGuiContext& context = *GImGui;
            return context.HoveredIdPreviousFrame == id || context.HoveredId == id;
        }


        ImU32 GetFrameColor(const ImGuiID id)
        {
            if (GImGui->ActiveId == id)
                return Colors::kFrameActive;

            return WasHovered(id) ? Colors::kFrameHovered : Colors::kFrame;
        }


        void DrawFocusBorder(const ImRect& rect)
        {
            ImGui::GetWindowDrawList()->AddRect(rect.Min,
                                                rect.Max,
                                                Themed(Colors::kAccent),
                                                ImGui::GetStyle().FrameRounding,
                                                Scaled(1.0f));
        }


        void DrawTextCentered(const ImRect& rect, const char* text, const ImU32 color)
        {
            const ImVec2 size = ImGui::CalcTextSize(text);
            const ImVec2 position(rect.Min.x + (rect.GetWidth() - size.x) * 0.5f,
                                  rect.Min.y + (rect.GetHeight() - size.y) * 0.5f);
            ImGui::GetWindowDrawList()->AddText(position, Themed(color), text);
        }


        //! Draw a formatted value and its units into a frame, aligned to its left or centered.
        void DrawValueText(const ImRect& frame, const char* value, const char* units, const ImU32 valueColor,
                           const ImU32 unitsColor, const bool isCentered)
        {
            const ImGuiStyle& style = ImGui::GetStyle();
            const bool hasUnits = units != nullptr && units[0] != 0;
            const ImVec2 valueSize = ImGui::CalcTextSize(value);
            const ImVec2 unitsSize = hasUnits ? ImGui::CalcTextSize(units) : ImVec2(0.0f, 0.0f);
            const float gap = hasUnits ? Scaled(4.0f) : 0.0f;
            const float y = frame.Min.y + (frame.GetHeight() - valueSize.y) * 0.5f;

            ImDrawList& drawList = *ImGui::GetWindowDrawList();
            const ImVec4 clip(frame.Min.x, frame.Min.y, frame.Max.x, frame.Max.y);
            float x = frame.Min.x + style.FramePadding.x;
            if (isCentered)
                x = Math::Max(x, frame.Min.x + (frame.GetWidth() - valueSize.x - gap - unitsSize.x) * 0.5f);

            if (hasUnits)
            {
                const float unitsX = isCentered ? x + valueSize.x + gap : frame.Max.x - style.FramePadding.x - unitsSize.x;
                drawList.AddText(nullptr, 0.0f, ImVec2(unitsX, y), Themed(unitsColor), units, nullptr, 0.0f, &clip);
            }

            const float valueMaxX =
                hasUnits && !isCentered ? frame.Max.x - style.FramePadding.x - unitsSize.x - gap : frame.Max.x;
            const ImVec4 valueClip(frame.Min.x, frame.Min.y, Math::Max(frame.Min.x, valueMaxX), frame.Max.y);
            drawList.AddText(nullptr, 0.0f, ImVec2(x, y), Themed(valueColor), value, nullptr, 0.0f, &valueClip);
        }


        float GetSliderFraction(const ImGuiDataType dataType, const void* value, const NumberDesc& desc)
        {
            const double number = ReadNumber(dataType, value);
            const double min = ReadNumber(dataType, desc.m_min);
            const double max = ReadNumber(dataType, desc.m_max);
            if (max <= min)
                return 0.0f;

            const bool isLogarithmic = (desc.m_flags & ImGuiSliderFlags_Logarithmic) != 0 && min > 0.0;
            if (isLogarithmic && number > 0.0)
                return static_cast<float>(Math::Clamp(std::log(number / min) / std::log(max / min), 0.0, 1.0));

            return static_cast<float>(Math::Clamp((number - min) / (max - min), 0.0, 1.0));
        }


        //! The axis tag of a vector component; dragging it changes the component like dragging its field.
        bool DrawAxisTag(const ImGuiDataType dataType, void* value, const uint32_t axis, const NumberDesc& desc)
        {
            const ImVec2 size(Scaled(kAxisTagWidth), ImGui::GetFrameHeight());
            const ImVec2 min = ImGui::GetCursorScreenPos();
            ImGui::InvisibleButton("##tag", size);

            const bool isHovered = ImGui::IsItemHovered() || ImGui::IsItemActive();
            if (isHovered)
                ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);

            ImDrawList& drawList = *ImGui::GetWindowDrawList();
            const ImVec2 max(min.x + size.x, min.y + size.y);
            const float rounding = ImGui::GetStyle().FrameRounding;
            drawList.AddRectFilled(min,
                                   max,
                                   Themed(isHovered ? Colors::kFrameHovered : kAxisTag),
                                   rounding,
                                   ImDrawFlags_RoundLeft);
            drawList.AddRectFilled(min,
                                   ImVec2(min.x + Scaled(2.0f), max.y),
                                   Themed(kAxisColors[axis]),
                                   rounding,
                                   ImDrawFlags_RoundLeft);
            {
                const FontScope font(Font::kSemiBold, 10.0f);
                DrawTextCentered(ImRect(ImVec2(min.x + Scaled(2.0f), min.y), max),
                                 kAxisNames[axis],
                                 isHovered ? Colors::kText : Colors::kTextSecondary);
            }

            const ImGuiIO& io = ImGui::GetIO();
            if (!ImGui::IsItemActive() || io.MouseDelta.x == 0.0f || (desc.m_flags & ImGuiSliderFlags_ReadOnly))
                return false;

            double speed = desc.m_speed;
            if (io.KeyShift)
                speed *= 10.0;
            else if (io.KeyAlt)
                speed *= 0.1;

            double number = ReadNumber(dataType, value) + io.MouseDelta.x * speed;
            if (desc.m_min && desc.m_max)
                number = Math::Clamp(number, ReadNumber(dataType, desc.m_min), ReadNumber(dataType, desc.m_max));

            if (!IsFloat(dataType))
                number = std::round(number);

            const double previous = ReadNumber(dataType, value);
            WriteNumber(dataType, value, number);
            return ReadNumber(dataType, value) != previous;
        }


        void DrawTemperatureTrack(const ImRect& frame, const float min, const float max)
        {
            ImDrawList& drawList = *ImGui::GetWindowDrawList();
            const float rounding = ImGui::GetStyle().FrameRounding;
            const float segmentWidth = frame.GetWidth() / static_cast<float>(kTemperatureSegments);

            // The rounded ends are solid; the gradient segments sit between them.
            drawList.AddRectFilled(frame.Min,
                                   ImVec2(frame.Min.x + rounding * 2.0f, frame.Max.y),
                                   Themed(GetTemperatureColor(min)),
                                   rounding,
                                   ImDrawFlags_RoundLeft);
            drawList.AddRectFilled(ImVec2(frame.Max.x - rounding * 2.0f, frame.Min.y),
                                   frame.Max,
                                   Themed(GetTemperatureColor(max)),
                                   rounding,
                                   ImDrawFlags_RoundRight);
            for (uint32_t segment = 0; segment < kTemperatureSegments; ++segment)
            {
                const float left = static_cast<float>(segment) / static_cast<float>(kTemperatureSegments);
                const float right = static_cast<float>(segment + 1) / static_cast<float>(kTemperatureSegments);
                const ImU32 leftColor = Themed(GetTemperatureColor(min + (max - min) * left));
                const ImU32 rightColor = Themed(GetTemperatureColor(min + (max - min) * right));
                const float x0 = Math::Max(frame.Min.x + segmentWidth * static_cast<float>(segment), frame.Min.x + rounding);
                const float x1 = Math::Min(frame.Min.x + segmentWidth * static_cast<float>(segment + 1), frame.Max.x - rounding);
                if (x1 > x0)
                {
                    drawList.AddRectFilledMultiColor(ImVec2(x0, frame.Min.y),
                                                     ImVec2(x1, frame.Max.y),
                                                     leftColor,
                                                     rightColor,
                                                     rightColor,
                                                     leftColor);
                }
            }
        }


        bool DrawTemperaturePresets(const char* popupId, float* kelvin, const float min, const float max)
        {
            if (!ImGui::BeginPopup(popupId))
                return false;

            bool changed = false;
            const float dotSize = Scaled(10.0f);
            for (const TemperaturePreset& preset : kTemperaturePresets)
            {
                if (preset.m_kelvin < min || preset.m_kelvin > max)
                    continue;

                ImGui::PushID(preset.m_label);
                const ImVec2 position = ImGui::GetCursorScreenPos();
                const bool isCurrent = std::abs(*kelvin - preset.m_kelvin) < 0.5f;
                if (ImGui::Selectable("##preset", isCurrent, ImGuiSelectableFlags_None, ImVec2(Scaled(200.0f), 0.0f)))
                {
                    *kelvin = preset.m_kelvin;
                    changed = true;
                }

                ImDrawList& drawList = *ImGui::GetWindowDrawList();
                const float lineHeight = ImGui::GetTextLineHeight();
                const ImVec2 center(position.x + dotSize * 0.5f, position.y + lineHeight * 0.5f);
                drawList.AddCircleFilled(center, dotSize * 0.5f, Themed(GetTemperatureColor(preset.m_kelvin)));
                drawList.AddText(ImVec2(position.x + dotSize + Scaled(6.0f), position.y), Themed(Colors::kText), preset.m_label);

                const festd::fixed_string value = Fmt::FixedFormat("{} K", static_cast<int32_t>(preset.m_kelvin));
                const float valueWidth = ImGui::CalcTextSize(value.c_str()).x;
                drawList.AddText(ImVec2(ImGui::GetItemRectMax().x - valueWidth, position.y),
                                 Themed(Colors::kTextMuted),
                                 value.c_str());
                ImGui::PopID();
            }

            if (changed)
                ImGui::CloseCurrentPopup();

            ImGui::EndPopup();
            return changed;
        }


        //! Text of the caption in uppercase; captions are short, so they are cut at a fixed length.
        void ToUpper(const char* text, festd::fixed_string& result)
        {
            result.clear();
            for (const char* c = text; *c != 0 && result.size() < result.capacity(); ++c)
            {
                const bool isLower = *c >= 'a' && *c <= 'z';
                result.append(1, isLower ? static_cast<char>(*c - 'a' + 'A') : *c);
            }
        }


        ImU32 GetToneColor(const Tone tone)
        {
            switch (tone)
            {
            case Tone::kInfo:
                return Colors::kAccentHovered;
            case Tone::kWarning:
                return Colors::kWarning;
            case Tone::kError:
                return Colors::kError;
            case Tone::kSuccess:
                return Colors::kSuccess;
            case Tone::kNeutral:
                break;
            }

            return Colors::kTextSecondary;
        }


        const char* GetToneIcon(const Tone tone)
        {
            switch (tone)
            {
            case Tone::kWarning:
                return FE_ICON_COD_WARNING;
            case Tone::kError:
                return FE_ICON_COD_ERROR;
            case Tone::kSuccess:
                return FE_ICON_COD_CHECK;
            case Tone::kInfo:
            case Tone::kNeutral:
                break;
            }

            return FE_ICON_COD_INFO;
        }
    } // namespace


    bool Button(const char* label, const ButtonKind kind, const ImVec2& size)
    {
        ImU32 colors[3] = { Colors::kButton, Colors::kButtonHovered, Colors::kButtonActive };
        ImU32 text = Colors::kText;
        switch (kind)
        {
        case ButtonKind::kPrimary:
            colors[0] = Colors::kAccentActive;
            colors[1] = Colors::kAccent;
            colors[2] = Colors::kAccentActive;
            text = kWhite;
            break;

        case ButtonKind::kGhost:
            colors[0] = kTransparent;
            colors[1] = Colors::kHover;
            colors[2] = kIconButtonActive;
            text = Colors::kTextSecondary;
            break;

        case ButtonKind::kDanger:
            colors[1] = WithAlpha(Colors::kError, 0.14f);
            colors[2] = WithAlpha(Colors::kError, 0.22f);
            text = Colors::kError;
            break;

        case ButtonKind::kSecondary:
            break;
        }

        ImGui::PushStyleColor(ImGuiCol_Button, colors[0]);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, colors[1]);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, colors[2]);
        ImGui::PushStyleColor(ImGuiCol_Text, text);
        const bool pressed = ImGui::Button(label, size);
        ImGui::PopStyleColor(4);
        return pressed;
    }


    bool IconButton(const char* icon, const char* tooltip, const bool isToggled)
    {
        ImGui::PushID(tooltip ? tooltip : icon);
        const float size = Scaled(kIconButtonSize);
        const ImVec2 min = ImGui::GetCursorScreenPos();
        const bool pressed = ImGui::InvisibleButton(icon, ImVec2(size, size));
        ImGui::PopID();

        const bool isHovered = ImGui::IsItemHovered();
        const bool isActive = ImGui::IsItemActive();
        ImU32 background = kTransparent;
        if (isToggled)
            background = Colors::kAccentBackground;
        else if (isActive)
            background = kIconButtonActive;
        else if (isHovered)
            background = kIconButtonHovered;

        ImU32 color = isHovered ? Colors::kText : Colors::kTextSecondary;
        if (isToggled)
            color = Colors::kAccentHovered;

        const ImRect rect(min, ImVec2(min.x + size, min.y + size));
        ImGui::GetWindowDrawList()->AddRectFilled(rect.Min, rect.Max, Themed(background), ImGui::GetStyle().FrameRounding);
        DrawTextCentered(rect, icon, color);
        if (tooltip)
            ImGui::SetItemTooltip("%s", tooltip);

        return pressed;
    }


    bool ToggleButton(const char* label, bool* value, const char* tooltip)
    {
        const ImGuiStyle& style = ImGui::GetStyle();
        const char* labelEnd = ImGui::FindRenderedTextEnd(label);
        const ImVec2 textSize = ImGui::CalcTextSize(label, labelEnd);
        const ImVec2 size(textSize.x + style.FramePadding.x * 2.0f, Scaled(kIconButtonSize));
        const ImVec2 min = ImGui::GetCursorScreenPos();
        const bool pressed = ImGui::InvisibleButton(label, size);
        if (pressed)
            *value = !*value;

        const bool isHovered = ImGui::IsItemHovered();
        ImU32 background = isHovered ? kIconButtonHovered : kTransparent;
        ImU32 color = isHovered ? Colors::kText : Colors::kTextMuted;
        if (*value)
        {
            background = Colors::kAccentBackground;
            color = Colors::kAccentHovered;
        }

        ImDrawList& drawList = *ImGui::GetWindowDrawList();
        drawList.AddRectFilled(min, ImVec2(min.x + size.x, min.y + size.y), Themed(background), style.FrameRounding);
        drawList.AddText(ImVec2(min.x + style.FramePadding.x, min.y + (size.y - textSize.y) * 0.5f),
                         Themed(color),
                         label,
                         labelEnd);
        if (tooltip)
            ImGui::SetItemTooltip("%s", tooltip);

        return pressed;
    }


    bool Checkbox(const char* label, bool* value)
    {
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
        ImGui::PushStyleColor(ImGuiCol_Border, *value ? Colors::kAccent : Colors::kCheckBorder);
        const bool changed = ImGui::Checkbox(label, value);
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
        return changed;
    }


    void Badge(const char* text, const Tone tone)
    {
        const FontScope font(Font::kSemiBold, 10.5f);
        const ImVec2 textSize = ImGui::CalcTextSize(text);
        const float height = Scaled(16.0f);
        const ImVec2 size(textSize.x + Scaled(12.0f), height);
        const float offset = Math::Max(0.0f, (ImGui::GetFrameHeight() - height) * 0.5f);
        const ImVec2 position = ImGui::GetCursorScreenPos();
        const ImVec2 min(position.x, position.y + offset);
        ImGui::Dummy(ImVec2(size.x, Math::Max(height, ImGui::GetFrameHeight())));

        const ImU32 color = GetToneColor(tone);
        const ImU32 background = tone == Tone::kNeutral ? MakeColor(0x2d3037) : WithAlpha(color, 0.14f);
        ImDrawList& drawList = *ImGui::GetWindowDrawList();
        drawList.AddRectFilled(min, ImVec2(min.x + size.x, min.y + height), Themed(background), height * 0.5f);
        drawList.AddText(ImVec2(min.x + Scaled(6.0f), min.y + (height - textSize.y) * 0.5f), Themed(color), text);
    }


    void Notice(const Tone tone, const char* text)
    {
        const ImU32 color = GetToneColor(tone);
        ImGui::PushStyleColor(ImGuiCol_Text, color);
        ImGui::TextUnformatted(GetToneIcon(tone));
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Text, tone == Tone::kNeutral ? Colors::kTextSecondary : color);
        ImGui::TextWrapped("%s", text);
        ImGui::PopStyleColor(2);
    }


    void Caption(const char* text)
    {
        festd::fixed_string upper;
        ToUpper(text, upper);

        const FontScope font(Font::kSemiBold, FontSize::kCaption);
        ImGui::Dummy(ImVec2(0.0f, Scaled(4.0f)));
        ImGui::PushStyleColor(ImGuiCol_Text, Colors::kTextMuted);
        ImGui::TextUnformatted(upper.c_str());
        ImGui::PopStyleColor();
    }


    bool SearchField(const char* id, char* buffer, const uint32_t bufferSize, const char* hint, const float width)
    {
        const ImGuiStyle& style = ImGui::GetStyle();
        const float iconWidth = ImGui::CalcTextSize(FE_ICON_COD_SEARCH).x;
        const ImVec2 min = ImGui::GetCursorScreenPos();

        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,
                            ImVec2(style.FramePadding.x + iconWidth + Scaled(4.0f), style.FramePadding.y));
        ImGui::SetNextItemWidth(width);
        const bool changed = ImGui::InputTextWithHint(id, hint, buffer, bufferSize);
        ImGui::PopStyleVar();

        const ImRect rect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
        if (ImGui::IsItemActive())
            DrawFocusBorder(rect);

        const float y = min.y + (rect.GetHeight() - ImGui::GetTextLineHeight()) * 0.5f;
        ImGui::GetWindowDrawList()->AddText(ImVec2(min.x + style.FramePadding.x, y),
                                            Themed(Colors::kTextMuted),
                                            FE_ICON_COD_SEARCH);
        return changed;
    }


    bool BeginCombo(const char* id, const char* preview, const ImGuiComboFlags flags)
    {
        ImGui::PushStyleColor(ImGuiCol_Button, Colors::kFrame);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Colors::kFrameHovered);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, Colors::kFrameActive);
        const bool isOpen = ImGui::BeginCombo(id, preview, flags);
        ImGui::PopStyleColor(3);
        return isOpen;
    }


    bool BeginSection(const char* label, const char* icon, const ImU32 iconColor, const bool defaultOpen)
    {
        const ImGuiStyle& style = ImGui::GetStyle();
        const float height = Scaled(kSectionHeight);
        const float paddingY = Math::Max(0.0f, (height - ImGui::GetFontSize()) * 0.5f);

        ImGui::PushStyleColor(ImGuiCol_Header, Colors::kHeader);
        ImGui::PushStyleColor(ImGuiCol_HeaderHovered, Colors::kHeaderHovered);
        ImGui::PushStyleColor(ImGuiCol_HeaderActive, Colors::kHeaderActive);
        ImGui::PushStyleColor(ImGuiCol_Text, Colors::kTextMuted);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(Scaled(4.0f), paddingY));

        ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_CollapsingHeader | ImGuiTreeNodeFlags_AllowOverlap;
        if (defaultOpen)
            flags |= ImGuiTreeNodeFlags_DefaultOpen;

        // The arrow is drawn by ImGui; the icon and the title replace its label.
        const ImVec2 min = ImGui::GetCursorScreenPos();
        const bool isOpen = ImGui::TreeNodeEx(label, flags, "");
        const float textX = min.x + ImGui::GetFontSize() + Scaled(4.0f) * 3.0f;
        ImGui::PopStyleVar();
        ImGui::PopStyleColor(4);

        const char* labelEnd = ImGui::FindRenderedTextEnd(label);
        const ImRect rect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
        ImDrawList& drawList = *ImGui::GetWindowDrawList();
        float x = textX;
        const float y = rect.Min.y + (rect.GetHeight() - ImGui::GetTextLineHeight()) * 0.5f;
        if (icon)
        {
            drawList.AddText(ImVec2(x, y), Themed(iconColor), icon);
            x += ImGui::CalcTextSize(icon).x + style.ItemInnerSpacing.x + Scaled(1.0f);
        }

        const FontScope font(Font::kSemiBold);
        const ImVec4 clip(rect.Min.x, rect.Min.y, rect.Max.x - style.FramePadding.x, rect.Max.y);
        drawList.AddText(nullptr, 0.0f, ImVec2(x, y), Themed(Colors::kText), label, labelEnd, 0.0f, &clip);
        return isOpen;
    }


    bool TreeRow(const char* id, const char* icon, const ImU32 iconColor, const char* label, const ImGuiTreeNodeFlags flags,
                 const ImU32 textColor)
    {
        const bool isFocused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
        const ImGuiStyle& style = ImGui::GetStyle();
        const float paddingY = Math::Max(0.0f, (Scaled(kRowHeight) - ImGui::GetFontSize()) * 0.5f);

        ImGui::PushStyleColor(ImGuiCol_Header, isFocused ? Colors::kSelection : Colors::kSelectionDim);
        ImGui::PushStyleColor(ImGuiCol_HeaderActive, isFocused ? Colors::kSelection : Colors::kSelectionDim);
        ImGui::PushStyleColor(ImGuiCol_Text, Colors::kTextMuted);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(style.FramePadding.x * 0.5f, paddingY));

        const ImVec2 min = ImGui::GetCursorScreenPos();
        const float arrowSpace = ImGui::GetFontSize() + ImGui::GetStyle().FramePadding.x * 2.0f;
        const bool isOpen =
            ImGui::TreeNodeEx(id, flags | ImGuiTreeNodeFlags_FramePadding | ImGuiTreeNodeFlags_SpanAvailWidth, "");
        ImGui::PopStyleVar();
        ImGui::PopStyleColor(3);

        const ImRect rect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
        const float y = rect.Min.y + (rect.GetHeight() - ImGui::GetTextLineHeight()) * 0.5f;
        float x = min.x + arrowSpace;
        ImDrawList& drawList = *ImGui::GetWindowDrawList();
        if (icon)
        {
            drawList.AddText(ImVec2(x, y), Themed(iconColor), icon);
            x += ImGui::CalcTextSize(icon).x + Scaled(4.0f);
        }

        const ImVec4 clip(rect.Min.x, rect.Min.y, rect.Max.x, rect.Max.y);
        drawList.AddText(nullptr, 0.0f, ImVec2(x, y), Themed(textColor), label, nullptr, 0.0f, &clip);
        return isOpen;
    }


    bool AssetTile(const char* id, const char* icon, const ImU32 typeColor, const char* name, const float width,
                   const bool isSelected)
    {
        const float padding = Scaled(4.0f);
        const float gap = Scaled(5.0f);
        const float lineHeight = ImGui::GetTextLineHeight();
        const float preview = width - padding * 2.0f;
        const ImVec2 size(width, padding + preview + gap + lineHeight * 2.0f + padding);
        const ImVec2 min = ImGui::GetCursorScreenPos();
        const bool pressed = ImGui::InvisibleButton(id, size);
        const bool isHovered = ImGui::IsItemHovered();
        const bool isFocused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);

        ImDrawList& drawList = *ImGui::GetWindowDrawList();
        const float rounding = Scaled(4.0f);
        const ImVec2 max(min.x + size.x, min.y + size.y);
        if (isSelected)
        {
            drawList.AddRectFilled(min, max, Themed(isFocused ? Colors::kSelection : Colors::kSelectionDim), rounding);
            drawList.AddRect(min, max, Themed(isFocused ? Colors::kAccent : WithAlpha(Colors::kAccent, 0.35f)), rounding);
        }
        else if (isHovered)
        {
            drawList.AddRectFilled(min, max, Themed(Colors::kHover), rounding);
        }

        // Preview: the type icon on a background tinted with the type color, and a type-colored strip at the bottom.
        const ImVec2 previewMin(min.x + padding, min.y + padding);
        const ImVec2 previewMax(previewMin.x + preview, previewMin.y + preview);
        const float previewRounding = Scaled(3.0f);
        const float strip = Scaled(2.0f);
        drawList.AddRectFilled(previewMin, previewMax, Themed(kTilePreview), previewRounding);
        drawList.AddRectFilled(previewMin, previewMax, Themed(WithAlpha(typeColor, 0.08f)), previewRounding);
        drawList.AddRectFilled(ImVec2(previewMin.x, previewMax.y - strip),
                               previewMax,
                               Themed(typeColor),
                               previewRounding,
                               ImDrawFlags_RoundBottom);

        const float iconSize = preview * 0.4f;
        ImFont* font = ImGui::GetFont();
        const ImVec2 iconExtent = ImGui::CalcTextSize(icon);
        const float iconScale = iconSize / ImGui::GetFontSize();
        const ImVec2 iconPosition(previewMin.x + (preview - iconExtent.x * iconScale) * 0.5f,
                                  previewMin.y + (preview - iconExtent.y * iconScale) * 0.5f);
        drawList.AddText(font, iconSize, iconPosition, Themed(typeColor), icon);

        // The name wraps to two lines at most.
        const ImVec2 namePosition(min.x + padding, previewMax.y + gap);
        const ImVec4 clip(namePosition.x, namePosition.y, max.x - padding, namePosition.y + lineHeight * 2.0f);
        drawList.AddText(font, ImGui::GetFontSize(), namePosition, Themed(Colors::kText), name, nullptr, preview, &clip);
        return pressed;
    }


    bool BeginPropertyGrid(const char* id)
    {
        constexpr ImGuiTableFlags kFlags = ImGuiTableFlags_Resizable | ImGuiTableFlags_SizingStretchProp
            | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_NoBordersInBodyUntilResize;
        if (!ImGui::BeginTable(id, 2, kFlags))
            return false;

        ImGui::TableSetupColumn("Property", ImGuiTableColumnFlags_WidthStretch, 0.38f);
        ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 0.62f);
        return true;
    }


    void EndPropertyGrid()
    {
        ImGui::EndTable();
    }


    bool PropertyRow(const char* label, const PropertyRowDesc& desc)
    {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();

        const ImVec2 start = ImGui::GetCursorScreenPos();
        const float height = ImGui::GetFrameHeight();
        const float cellWidth = Math::Max(ImGui::GetContentRegionAvail().x, 1.0f);
        const ImGuiTable* table = ImGui::GetCurrentTable();
        const bool isRowHovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows)
            && ImGui::IsMouseHoveringRect(ImVec2(table->WorkRect.Min.x, start.y),
                                          ImVec2(table->WorkRect.Max.x, start.y + height),
                                          false);

        // The reset button sits at the end of the label column while the row is hovered.
        bool isResetPressed = false;
        float labelWidth = cellWidth;
        if (desc.m_isModified && desc.m_canReset)
        {
            labelWidth = Math::Max(cellWidth - height, 1.0f);
            if (isRowHovered)
            {
                ImGui::SetCursorScreenPos(ImVec2(start.x + labelWidth, start.y));
                ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, 0.0f));
                isResetPressed = ImGui::InvisibleButton("##reset", ImVec2(height, height));
                ImGui::PopStyleVar();
                const ImRect rect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
                if (ImGui::IsItemHovered())
                {
                    ImGui::GetWindowDrawList()->AddRectFilled(rect.Min,
                                                              rect.Max,
                                                              Themed(kIconButtonHovered),
                                                              ImGui::GetStyle().FrameRounding);
                }

                DrawTextCentered(rect, FE_ICON_COD_DISCARD, ImGui::IsItemHovered() ? Colors::kText : Colors::kTextSecondary);
                ImGui::SetItemTooltip("Reset to default");
            }
        }

        ImGui::SetCursorScreenPos(start);
        ImGui::InvisibleButton(label, ImVec2(labelWidth, height));
        if (desc.m_tooltip && desc.m_tooltip[0] != 0)
            ImGui::SetItemTooltip("%s", desc.m_tooltip);

        ImDrawList& drawList = *ImGui::GetWindowDrawList();
        if (desc.m_isModified)
        {
            const float inset = Scaled(5.0f);
            drawList.AddRectFilled(ImVec2(start.x, start.y + inset),
                                   ImVec2(start.x + Scaled(kModifiedBarWidth), start.y + height - inset),
                                   Themed(Colors::kAccent),
                                   Scaled(1.0f));
        }

        const char* labelEnd = ImGui::FindRenderedTextEnd(label);
        const ImU32 color = desc.m_isModified || isRowHovered ? Colors::kText : Colors::kTextSecondary;
        const ImVec2 textMin(start.x + Scaled(kLabelIndent), start.y + ImGui::GetStyle().FramePadding.y);
        const ImVec2 textMax(start.x + labelWidth, start.y + height);
        ImGui::PushStyleColor(ImGuiCol_Text, color);
        ImGui::RenderTextEllipsis(&drawList, textMin, textMax, textMax.x, label, labelEnd, nullptr);
        ImGui::PopStyleColor();

        ImGui::TableNextColumn();
        ImGui::SetNextItemWidth(-FLT_MIN);
        return isResetPressed;
    }


    bool PropertyTreeRow(const char* label, const PropertyRowDesc& desc, const ImGuiTreeNodeFlags flags)
    {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();

        const ImVec2 start = ImGui::GetCursorScreenPos();
        const float height = ImGui::GetFrameHeight();
        ImGui::PushStyleColor(ImGuiCol_Text, Colors::kText);
        const bool isOpen = ImGui::TreeNodeEx(label, flags | ImGuiTreeNodeFlags_SpanLabelWidth | ImGuiTreeNodeFlags_FramePadding);
        ImGui::PopStyleColor();

        if (desc.m_tooltip && desc.m_tooltip[0] != 0)
            ImGui::SetItemTooltip("%s", desc.m_tooltip);

        if (desc.m_isModified)
        {
            const float inset = Scaled(5.0f);
            ImGui::GetWindowDrawList()->AddRectFilled(
                ImVec2(start.x - Scaled(4.0f), start.y + inset),
                ImVec2(start.x - Scaled(4.0f - kModifiedBarWidth), start.y + height - inset),
                Themed(Colors::kAccent),
                Scaled(1.0f));
        }

        return isOpen;
    }


    bool DragNumber(const char* id, const ImGuiDataType dataType, void* value, const NumberDesc& desc)
    {
        const ImGuiID itemId = ImGui::GetID(id);
        const bool wasTyping = ImGui::TempInputIsActive(itemId);

        // ImGui centers the value; the control draws it on the left with its units on the right instead.
        if (!wasTyping)
            ImGui::PushStyleColor(ImGuiCol_Text, kTransparent);

        const bool changed =
            ImGui::DragScalar(id, dataType, value, desc.m_speed, desc.m_min, desc.m_max, desc.m_format, desc.m_flags);
        if (!wasTyping)
            ImGui::PopStyleColor();

        const ImRect frame(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
        if (ImGui::TempInputIsActive(itemId))
        {
            DrawFocusBorder(frame);
            return changed;
        }

        if (ImGui::IsItemHovered() || ImGui::IsItemActive())
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);

        char text[64];
        ImGui::DataTypeFormatString(text, sizeof(text), dataType, value, desc.m_format ? desc.m_format : "%g");
        const bool isReadOnly = (desc.m_flags & ImGuiSliderFlags_ReadOnly) != 0;
        DrawValueText(frame, text, desc.m_units, isReadOnly ? Colors::kTextSecondary : Colors::kText, Colors::kTextMuted, false);
        return changed;
    }


    bool SliderNumber(const char* id, const ImGuiDataType dataType, void* value, const NumberDesc& desc)
    {
        FE_AssertDebug(desc.m_min && desc.m_max, "Sliders need limits");

        const ImGuiID itemId = ImGui::GetID(id);
        const bool wasTyping = ImGui::TempInputIsActive(itemId);
        ImGui::PushStyleColor(ImGuiCol_SliderGrab, kTransparent);
        ImGui::PushStyleColor(ImGuiCol_SliderGrabActive, kTransparent);
        if (!wasTyping)
            ImGui::PushStyleColor(ImGuiCol_Text, kTransparent);

        const bool changed = ImGui::SliderScalar(id, dataType, value, desc.m_min, desc.m_max, desc.m_format, desc.m_flags);
        ImGui::PopStyleColor(wasTyping ? 2 : 3);

        const ImRect frame(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
        if (ImGui::TempInputIsActive(itemId))
        {
            DrawFocusBorder(frame);
            return changed;
        }

        const float fraction = GetSliderFraction(dataType, value, desc);
        if (fraction > 0.0f)
        {
            const ImVec2 fillMax(frame.Min.x + frame.GetWidth() * fraction, frame.Max.y);
            const ImDrawFlags corners = fraction >= 1.0f ? ImDrawFlags_RoundAll : ImDrawFlags_RoundLeft;
            ImGui::GetWindowDrawList()->AddRectFilled(frame.Min,
                                                      fillMax,
                                                      Themed(Colors::kAccentFill),
                                                      ImGui::GetStyle().FrameRounding,
                                                      corners);
        }

        char text[64];
        ImGui::DataTypeFormatString(text, sizeof(text), dataType, value, desc.m_format ? desc.m_format : "%g");
        DrawValueText(frame, text, desc.m_units, Colors::kText, Colors::kTextMuted, true);
        return changed;
    }


    bool SliderFloat(const char* id, float* value, const float min, const float max, const char* format, const char* units,
                     const ImGuiSliderFlags flags)
    {
        NumberDesc desc;
        desc.m_min = &min;
        desc.m_max = &max;
        desc.m_format = format;
        desc.m_units = units;
        desc.m_flags = flags;
        return SliderNumber(id, ImGuiDataType_Float, value, desc);
    }


    bool SliderInt(const char* id, int32_t* value, const int32_t min, const int32_t max, const char* units)
    {
        NumberDesc desc;
        desc.m_min = &min;
        desc.m_max = &max;
        desc.m_format = "%d";
        desc.m_units = units;
        return SliderNumber(id, ImGuiDataType_S32, value, desc);
    }


    bool DragAxes(const char* id, const ImGuiDataType dataType, void* values, const uint32_t count, const NumberDesc& desc)
    {
        FE_AssertDebug(count > 0 && count <= 4);

        const ImGuiStyle& style = ImGui::GetStyle();
        const float spacing = Scaled(3.0f);
        const float width = ImGui::CalcItemWidth();
        const float axisWidth = Math::Max(1.0f, (width - spacing * static_cast<float>(count - 1)) / static_cast<float>(count));
        const float tagWidth = Scaled(kAxisTagWidth);
        const uint32_t stride = static_cast<uint32_t>(ImGui::DataTypeGetInfo(dataType)->Size);

        bool changed = false;
        ImGui::PushID(id);
        for (uint32_t axis = 0; axis < count; ++axis)
        {
            if (axis > 0)
                ImGui::SameLine(0.0f, spacing);

            ImGui::PushID(static_cast<int32_t>(axis));
            void* value = static_cast<std::byte*>(values) + axis * stride;

            // The field's background is drawn first, so its square left edge joins the tag.
            const ImVec2 min = ImGui::GetCursorScreenPos();
            const ImGuiID fieldId = ImGui::GetID("##value");
            const ImVec2 fieldMin(min.x + tagWidth, min.y);
            const ImVec2 fieldMax(min.x + axisWidth, min.y + ImGui::GetFrameHeight());
            ImGui::GetWindowDrawList()->AddRectFilled(fieldMin,
                                                      fieldMax,
                                                      Themed(GetFrameColor(fieldId)),
                                                      style.FrameRounding,
                                                      ImDrawFlags_RoundRight);

            changed |= DrawAxisTag(dataType, value, axis, desc);
            ImGui::SameLine(0.0f, 0.0f);

            ImGui::PushStyleColor(ImGuiCol_FrameBg, kTransparent);
            ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, kTransparent);
            ImGui::PushStyleColor(ImGuiCol_FrameBgActive, kTransparent);
            ImGui::SetNextItemWidth(Math::Max(1.0f, axisWidth - tagWidth));
            changed |= DragNumber("##value", dataType, value, desc);
            ImGui::PopStyleColor(3);
            ImGui::PopID();
        }

        ImGui::PopID();
        return changed;
    }


    ImU32 GetTemperatureColor(const float kelvin)
    {
        // The hue at full brightness, encoded like every other UI color.
        const Vector3 blackbody = Math::BlackbodyLinearColor(kelvin);
        const Vector3 linear = blackbody / Math::Max(blackbody.x, Math::Max(blackbody.y, blackbody.z));
        const Color4F color(Math::LinearToSrgb(linear.x), Math::LinearToSrgb(linear.y), Math::LinearToSrgb(linear.z), 1.0f);
        return color.ToBytes();
    }


    bool TemperatureSlider(const char* id, float* kelvin, const float min, const float max)
    {
        const float softMin = Math::Max(kSoftMinTemperature, min);
        const float softMax = Math::Min(kSoftMaxTemperature, max);
        const float spacing = Scaled(3.0f);
        const float swatchWidth = Scaled(kSwatchWidth);
        const float sliderWidth = Math::Max(1.0f, ImGui::CalcItemWidth() - swatchWidth - spacing);

        ImGui::PushID(id);
        const ImGuiID sliderId = ImGui::GetID("##track");
        const bool wasTyping = ImGui::TempInputIsActive(sliderId);
        const ImVec2 trackMin = ImGui::GetCursorScreenPos();
        const ImRect track(trackMin, ImVec2(trackMin.x + sliderWidth, trackMin.y + ImGui::GetFrameHeight()));
        if (!wasTyping)
            DrawTemperatureTrack(track, softMin, softMax);

        // The slider covers the recommended range; typed values may go beyond it up to the limits.
        ImGui::PushStyleColor(ImGuiCol_FrameBg, kTransparent);
        ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, kTransparent);
        ImGui::PushStyleColor(ImGuiCol_FrameBgActive, kTransparent);
        ImGui::PushStyleColor(ImGuiCol_SliderGrab, kTransparent);
        ImGui::PushStyleColor(ImGuiCol_SliderGrabActive, kTransparent);
        if (!wasTyping)
            ImGui::PushStyleColor(ImGuiCol_Text, kTransparent);

        ImGui::SetNextItemWidth(sliderWidth);
        bool changed = ImGui::SliderFloat("##track", kelvin, softMin, softMax, "%.0f");
        ImGui::PopStyleColor(wasTyping ? 5 : 6);
        if (changed)
            *kelvin = Math::Clamp(*kelvin, min, max);

        if (ImGui::TempInputIsActive(sliderId))
        {
            DrawFocusBorder(track);
        }
        else
        {
            ImDrawList& drawList = *ImGui::GetWindowDrawList();
            const float fraction = Math::Clamp((*kelvin - softMin) / Math::Max(softMax - softMin, 1.0f), 0.0f, 1.0f);
            const float x = track.Min.x + track.GetWidth() * fraction;
            drawList.AddRectFilled(ImVec2(x - Scaled(1.0f), track.Min.y),
                                   ImVec2(x + Scaled(1.0f), track.Max.y),
                                   Themed(Colors::kTextDark));
            drawList.AddRectFilled(ImVec2(x + Scaled(1.0f), track.Min.y),
                                   ImVec2(x + Scaled(2.0f), track.Max.y),
                                   Themed(WithAlpha(kWhite, 0.85f)));

            const bool isOutsideRecommended = *kelvin < softMin || *kelvin > softMax;
            if (isOutsideRecommended)
            {
                drawList.AddRect(track.Min, track.Max, Themed(Colors::kWarning), ImGui::GetStyle().FrameRounding, Scaled(1.0f));
                ImGui::SetItemTooltip("Outside the recommended range %.0f - %.0f K", softMin, softMax);
            }

            const FontScope font(Font::kSemiBold);
            const festd::fixed_string text = Fmt::FixedFormat("{:.0f}", *kelvin);
            DrawValueText(track, text.c_str(), "K", Colors::kTextDark, WithAlpha(Colors::kTextDark, 0.7f), true);
        }

        ImGui::SameLine(0.0f, spacing);
        const ImVec2 swatchMin = ImGui::GetCursorScreenPos();
        if (ImGui::InvisibleButton("##swatch", ImVec2(swatchWidth, ImGui::GetFrameHeight())))
            ImGui::OpenPopup("##presets");

        ImGui::SetItemTooltip("Resulting light color\nClick for presets");
        const bool isPopupOpen = ImGui::IsPopupOpen("##presets");
        const ImVec2 swatchMax(swatchMin.x + swatchWidth, swatchMin.y + ImGui::GetFrameHeight());
        ImDrawList& drawList = *ImGui::GetWindowDrawList();
        drawList.AddRectFilled(swatchMin, swatchMax, Themed(GetTemperatureColor(*kelvin)), ImGui::GetStyle().FrameRounding);
        if (isPopupOpen)
            drawList.AddRect(swatchMin, swatchMax, Themed(Colors::kAccent), ImGui::GetStyle().FrameRounding);

        changed |= DrawTemperaturePresets("##presets", kelvin, min, max);
        ImGui::PopID();
        return changed;
    }


    bool SegmentedControl(const char* id, uint32_t* current, const festd::span<const SegmentOption> options)
    {
        if (options.empty())
            return false;

        const float width = ImGui::CalcItemWidth();
        const float height = ImGui::GetFrameHeight();
        const float inset = Scaled(2.0f);
        const ImVec2 min = ImGui::GetCursorScreenPos();
        const ImGuiStyle& style = ImGui::GetStyle();

        ImDrawList& drawList = *ImGui::GetWindowDrawList();
        drawList.AddRectFilled(min, ImVec2(min.x + width, min.y + height), Themed(Colors::kFrame), style.FrameRounding);

        const float optionWidth = (width - inset * static_cast<float>(options.size() + 1)) / static_cast<float>(options.size());
        bool changed = false;
        ImGui::PushID(id);
        for (uint32_t index = 0; index < options.size(); ++index)
        {
            const SegmentOption& option = options[index];
            const ImVec2 optionMin(min.x + inset + (optionWidth + inset) * static_cast<float>(index), min.y + inset);
            const ImVec2 optionMax(optionMin.x + optionWidth, min.y + height - inset);
            ImGui::SetCursorScreenPos(optionMin);
            ImGui::PushID(static_cast<int32_t>(index));
            if (ImGui::InvisibleButton("##option", ImVec2(Math::Max(optionWidth, 1.0f), optionMax.y - optionMin.y))
                && *current != index)
            {
                *current = index;
                changed = true;
            }

            ImGui::PopID();

            const bool isActive = *current == index;
            const bool isHovered = ImGui::IsItemHovered();
            if (isActive)
                drawList.AddRectFilled(optionMin, optionMax, Themed(Colors::kButtonHovered), Scaled(2.0f));
            else if (isHovered)
                drawList.AddRectFilled(optionMin, optionMax, Themed(MakeColor(0xffffff, 0.05f)), Scaled(2.0f));

            const ImVec2 labelSize = ImGui::CalcTextSize(option.m_label);
            const float iconWidth = option.m_icon ? ImGui::CalcTextSize(option.m_icon).x + Scaled(4.0f) : 0.0f;
            const float contentWidth = Math::Min(iconWidth + labelSize.x, optionWidth);
            float x = optionMin.x + (optionWidth - contentWidth) * 0.5f;
            const float y = min.y + (height - labelSize.y) * 0.5f;
            const ImVec4 clip(optionMin.x, optionMin.y, optionMax.x, optionMax.y);
            if (option.m_icon)
            {
                drawList.AddText(nullptr,
                                 0.0f,
                                 ImVec2(x, y),
                                 Themed(isActive ? Colors::kAccentHovered : Colors::kTextSecondary),
                                 option.m_icon,
                                 nullptr,
                                 0.0f,
                                 &clip);
                x += iconWidth;
            }

            const ImU32 color = isActive || isHovered ? Colors::kText : Colors::kTextSecondary;
            drawList.AddText(nullptr, 0.0f, ImVec2(x, y), Themed(color), option.m_label, nullptr, 0.0f, &clip);
        }

        ImGui::PopID();
        ImGui::SetCursorScreenPos(min);
        ImGui::Dummy(ImVec2(width, height));
        return changed;
    }
} // namespace FE::UI
