#pragma once
#include <Core/RTTI/RTTI.h>

//! Metadata that tells the editor how to show reflected values. It is plain data, so runtime modules can annotate their types
//! without depending on the editor, and shipping builds pay nothing for it.
namespace FE::Editor
{
    //! @brief Draw the fields of a struct, or the rows of a multi-row drawer, at the parent level instead of a nested node.
    //!
    //! The only visible field of a struct is inlined without this attribute; NoInline opts out of that.
    struct Inline final : public Rtti::MetaAttributeBase
    {
    };


    struct NoInline final : public Rtti::MetaAttributeBase
    {
    };


    //! @brief Draw the value with a property drawer registered under this name, e.g. "Quaternion" for raw components.
    struct Drawer final : public Rtti::MetaAttributeBase
    {
        constexpr explicit Drawer(const festd::ascii_view name)
            : m_name(name)
        {
        }

        festd::ascii_view m_name;
    };


    //! @brief Inclusive limits of a numeric value, in stored units.
    struct Range final : public Rtti::MetaAttributeBase
    {
        constexpr Range(const double min, const double max)
            : m_min(min)
            , m_max(max)
        {
        }

        double m_min;
        double m_max;
    };


    //! @brief Change of a dragged numeric value per pixel, in displayed units.
    struct Speed final : public Rtti::MetaAttributeBase
    {
        constexpr explicit Speed(const float speed)
            : m_speed(speed)
        {
        }

        float m_speed;
    };


    //! @brief Unit suffix shown after a numeric value, e.g. "m" or "lm".
    struct Units final : public Rtti::MetaAttributeBase
    {
        constexpr explicit Units(const festd::ascii_view units)
            : m_units(units)
        {
        }

        festd::ascii_view m_units;
    };


    //! @brief Show an angle stored in radians as degrees.
    struct Degrees final : public Rtti::MetaAttributeBase
    {
    };


    struct Tooltip final : public Rtti::MetaAttributeBase
    {
        constexpr explicit Tooltip(const festd::ascii_view text)
            : m_text(text)
        {
        }

        festd::ascii_view m_text;
    };


    //! @brief Show the value without allowing edits.
    struct ReadOnly final : public Rtti::MetaAttributeBase
    {
    };


    //! @brief Edit a Vector3 or Vector4 as a color; HDR colors allow values above one.
    struct Color final : public Rtti::MetaAttributeBase
    {
        constexpr explicit Color(const bool hdr = false)
            : m_hdr(hdr)
        {
        }

        bool m_hdr;
    };
} // namespace FE::Editor
