#pragma once
#include <Core/RTTI/Traversal.h>
#include <festd/string.h>

namespace FE::Commands
{
    //! @brief Parse a textual path into a value, e.g. "local.translation" or "bindings[2].scale".
    //!
    //! A field is named by its reflected name without the "m_" prefix, with a case-insensitive first letter. "[i]" selects an
    //! element, "@i" a base, "#i" a variant alternative (only the active one resolves) and "*" a dynamic value. The text
    //! form is stable across reorderings of fields, unlike Rtti::ValuePath indices.
    //!
    //! @return The value the path resolves to; null with an error message when it does not resolve.
    Rtti::ValueRef ParseValuePath(const Rtti::Type& type, void* value, festd::string_view text, Rtti::ValuePath& path,
                                  festd::string& error);


    //! @brief Format a value path resolved in a value of the given type; the inverse of ParseValuePath.
    bool FormatValuePath(const Rtti::Type& type, void* value, festd::span<const Rtti::PathStep> path, festd::string& result);
} // namespace FE::Commands
