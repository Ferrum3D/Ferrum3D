#include <Core/Strings/Format.h>
#include <DevTools/ValuePathText.h>
#include <charconv>

namespace FE::Commands
{
    namespace
    {
        char ToLower(const char c)
        {
            return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
        }


        //! Script-facing field name: "m_castShadows" is "castShadows" and also matches "CastShadows".
        festd::ascii_view GetFieldName(const Rtti::FieldInfo& field)
        {
            festd::ascii_view name = field.m_name;
            if (name.starts_with("m_"))
                name = name.substr(2);

            return name;
        }


        bool MatchesField(const Rtti::FieldInfo& field, const festd::ascii_view name)
        {
            if (field.m_name == name)
                return true;

            const festd::ascii_view fieldName = GetFieldName(field);
            if (fieldName.empty() || fieldName.size() != name.size())
                return false;

            return ToLower(fieldName.front()) == ToLower(name.front()) && fieldName.substr(1) == name.substr(1);
        }


        bool ParseIndex(const festd::ascii_view text, uint32_t& index)
        {
            const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), index);
            return error == std::errc{} && end == text.data() + text.size();
        }


        //! Splits the next step off the front of the text and resolves it in the current value.
        struct StepParser final
        {
            festd::ascii_view m_text;
            festd::string& m_error;

            bool Parse(const Rtti::Type& type, void* value, Rtti::PathStep& step)
            {
                if (m_text.front() == '[')
                    return ParseBracket(step);

                if (m_text.front() == '@' || m_text.front() == '#')
                    return ParsePrefixed(step);

                if (m_text.front() == '*')
                {
                    m_text.remove_prefix(1);
                    step = { Rtti::PathStep::Kind::kDynamic, 0 };
                    return true;
                }

                return ParseField(type, value, step);
            }

        private:
            festd::ascii_view TakeToken()
            {
                const size_t end = m_text.find_first_of(".[");
                const festd::ascii_view token = m_text.substr(0, end);
                m_text.remove_prefix(token.size());
                return token;
            }

            bool ParseBracket(Rtti::PathStep& step)
            {
                const size_t close = m_text.find(']');
                uint32_t index = 0;
                if (close == festd::ascii_view::npos || !ParseIndex(m_text.substr(1, close - 1), index))
                {
                    m_error = "Expected an element index such as [2]";
                    return false;
                }

                m_text.remove_prefix(close + 1);
                step = { Rtti::PathStep::Kind::kElement, index };
                return true;
            }

            bool ParsePrefixed(Rtti::PathStep& step)
            {
                const auto kind = m_text.front() == '@' ? Rtti::PathStep::Kind::kBase : Rtti::PathStep::Kind::kAlternative;
                m_text.remove_prefix(1);

                uint32_t index = 0;
                if (!ParseIndex(TakeToken(), index))
                {
                    m_error = "Expected an index after @ or #";
                    return false;
                }

                step = { kind, index };
                return true;
            }

            bool ParseField(const Rtti::Type& type, void* value, Rtti::PathStep& step)
            {
                const festd::ascii_view name = TakeToken();
                if (type.m_shape == Rtti::TypeShape::kDynamic)
                {
                    // Fields of a dynamic value belong to its held value.
                    const Rtti::ValueRef held = Rtti::ResolveStep(type, value, { Rtti::PathStep::Kind::kDynamic, 0 });
                    if (!held)
                    {
                        m_error = Fmt::Format("Field '{}' is in an empty dynamic value", name);
                        return false;
                    }

                    m_text = festd::ascii_view(name.data(), name.size() + m_text.size());
                    step = { Rtti::PathStep::Kind::kDynamic, 0 };
                    return true;
                }

                for (uint32_t index = 0; index < type.m_fields.size(); ++index)
                {
                    if (MatchesField(type.m_fields[index], name))
                    {
                        step = { Rtti::PathStep::Kind::kField, index };
                        return true;
                    }
                }

                m_error = Fmt::Format("{} has no field '{}'", type.m_name, name);
                return false;
            }
        };
    } // namespace


    Rtti::ValueRef ParseValuePath(const Rtti::Type& type, void* value, const festd::string_view text, Rtti::ValuePath& path,
                                  festd::string& error)
    {
        path.clear();
        Rtti::ValueRef current{ &type, value };
        StepParser parser{ festd::ascii_view(text.data(), text.size()), error };
        while (!parser.m_text.empty())
        {
            if (parser.m_text.front() == '.')
                parser.m_text.remove_prefix(1);

            Rtti::PathStep step;
            if (parser.m_text.empty() || !parser.Parse(*current.m_type, current.m_value, step))
            {
                if (error.empty())
                    error = "Expected a field name";

                return {};
            }

            const Rtti::ValueRef next = Rtti::ResolveStep(*current.m_type, current.m_value, step);
            if (!next)
            {
                error = Fmt::Format("Path '{}' does not resolve in {}", text, type.m_name);
                return {};
            }

            path.push_back(step);
            current = next;
        }

        return current;
    }


    bool FormatValuePath(const Rtti::Type& type, void* value, const festd::span<const Rtti::PathStep> path, festd::string& result)
    {
        result.clear();
        Rtti::ValueRef current{ &type, value };
        for (const Rtti::PathStep& step : path)
        {
            switch (step.m_kind)
            {
            case Rtti::PathStep::Kind::kField:
                {
                    if (step.m_index >= current.m_type->m_fields.size())
                        return false;

                    if (!result.empty())
                        result.append(".");

                    const festd::ascii_view name = GetFieldName(current.m_type->m_fields[step.m_index]);
                    result.append(name.data(), static_cast<uint32_t>(name.size()));
                    break;
                }

            case Rtti::PathStep::Kind::kElement:
                result.append(Fmt::FixedFormat("[{}]", step.m_index).c_str());
                break;

            case Rtti::PathStep::Kind::kBase:
                result.append(Fmt::FixedFormat("{}@{}", result.empty() ? "" : ".", step.m_index).c_str());
                break;

            case Rtti::PathStep::Kind::kAlternative:
                result.append(Fmt::FixedFormat("{}#{}", result.empty() ? "" : ".", step.m_index).c_str());
                break;

            case Rtti::PathStep::Kind::kDynamic:
                result.append(Fmt::FixedFormat("{}*", result.empty() ? "" : ".").c_str());
                break;
            }

            current = Rtti::ResolveStep(*current.m_type, current.m_value, step);
            if (!current)
                return false;
        }

        return true;
    }
} // namespace FE::Commands
