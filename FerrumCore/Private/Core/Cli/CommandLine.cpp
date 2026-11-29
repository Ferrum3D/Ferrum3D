#include <Core/CLI/CommandLine.h>
#include <Core/Strings/Encoding.h>
#include <Core/Strings/Format.h>
#include <festd/vector.h>

namespace FE::Cli
{
    namespace
    {
        template<class T>
        [[nodiscard]] festd::string_view GetAttribute(const festd::span<const Rtti::Attribute> attributes)
        {
            if (const T* attribute = Rtti::TryGetAttribute<T>(attributes))
                return attribute->m_value;

            return {};
        }


        [[nodiscard]] bool IsDerivedFrom(const Rtti::Type& type, const Rtti::TypeID baseType)
        {
            if (type.m_id == baseType)
                return true;

            for (const Rtti::TypeID typeID : type.m_baseTypes)
            {
                if (typeID == baseType)
                    return true;
            }

            return false;
        }


        //! Commands listed by a help message.
        constexpr uint32_t kMaxHelpCommands = 64;
        //! Labels longer than this put their description on the next line.
        constexpr uint32_t kMaxHelpLabelWidth = 30;


        template<class TString>
        void AppendInferredName(TString& result, festd::string_view name, const bool stripMemberPrefix)
        {
            if (stripMemberPrefix && name.starts_with("m_"))
                name = name.substr(2);

            for (uint32_t index = 0; index < name.size(); ++index)
            {
                const char value = name.data()[index];
                if (value == '_')
                {
                    result += '-';
                    continue;
                }

                if (ASCII::IsUpper(value) && index > 0)
                    result += '-';
                result += ASCII::ToLower(value);
            }
        }


        template<class TString>
        void AppendCommandName(TString& result, const Rtti::Type& type)
        {
            const festd::string_view explicitName = GetAttribute<Name>(type.m_attributes);
            if (!explicitName.empty())
                result.append(explicitName);
            else
                AppendInferredName(result, type.m_name, false);
        }


        template<class TString>
        void AppendOptionName(TString& result, const Rtti::FieldInfo& field)
        {
            const festd::string_view explicitName = GetAttribute<Name>(field.m_attributes);
            if (!explicitName.empty())
                result.append(explicitName);
            else
                AppendInferredName(result, field.m_name, true);
        }


        [[nodiscard]] bool NameMatches(festd::string_view name, const Rtti::Type& type)
        {
            festd::fixed_string inferred;
            const festd::string_view explicitName = GetAttribute<Name>(type.m_attributes);
            if (!explicitName.empty())
                return explicitName == name;

            for (uint32_t index = 0; index < type.m_name.length(); ++index)
            {
                const char value = type.m_name[index];
                if (ASCII::IsUpper(value) && index > 0)
                    inferred += '-';
                inferred += ASCII::ToLower(value);
            }

            return inferred == name;
        }


        [[nodiscard]] bool NameMatches(festd::string_view name, const Rtti::FieldInfo& field)
        {
            const festd::string_view explicitName = GetAttribute<Name>(field.m_attributes);
            if (!explicitName.empty())
                return explicitName == name;

            festd::fixed_string inferred;
            festd::string_view fieldName{ field.m_name };
            if (fieldName.starts_with("m_"))
                fieldName = fieldName.substr(2);

            for (uint32_t index = 0; index < fieldName.size(); ++index)
            {
                const char value = fieldName.data()[index];
                if (value == '_')
                    inferred += '-';
                else
                {
                    if (ASCII::IsUpper(value) && index > 0)
                        inferred += '-';
                    inferred += ASCII::ToLower(value);
                }
            }

            return inferred == name;
        }


        [[nodiscard]] bool HasParent(const Rtti::Type& type, const Rtti::Type& parent)
        {
            const festd::string_view parentName = GetAttribute<Parent>(type.m_attributes);
            return parentName == parent.m_name || parentName == parent.m_qualifiedName;
        }


        [[nodiscard]] const Rtti::Type* FindTypeByName(const festd::string_view name)
        {
            if (name.empty())
                return nullptr;

            if (const Rtti::Type* typeByName = Rtti::TypeRegistry::FindType(festd::ascii_view{ name.data(), name.size() }))
                return typeByName;

            const Rtti::Type* result = nullptr;
            for (const Rtti::Type& candidate : Rtti::TypeRegistry::GetTypes())
            {
                if (candidate.m_name != name)
                    continue;

                FE_Assert(result == nullptr, "Ambiguous CLI command type name");
                result = &candidate;
            }

            return result;
        }


        [[nodiscard]] const Rtti::Type* FindParentType(const Rtti::Type& type)
        {
            return FindTypeByName(GetAttribute<Parent>(type.m_attributes));
        }


        [[nodiscard]] bool IsOptionField(const Rtti::FieldInfo& field)
        {
            return field.m_type->m_id == Rtti::GetTypeID<Flag>() || field.m_type->m_id == Rtti::GetTypeID<Option>();
        }


        [[nodiscard]] bool IsCommandNameLess(const Rtti::Type& lhs, const Rtti::Type& rhs)
        {
            festd::fixed_string lhsName;
            festd::fixed_string rhsName;
            AppendCommandName(lhsName, lhs);
            AppendCommandName(rhsName, rhs);
            return lhsName < rhsName;
        }


        //! "--name <value>" for an option, "--name" for a flag.
        void AppendOptionLabel(festd::fixed_string& result, const Rtti::FieldInfo& field)
        {
            result.append("--");
            AppendOptionName(result, field);
            if (field.m_type->m_id != Rtti::GetTypeID<Option>())
                return;

            const festd::string_view valueName = GetAttribute<ValueName>(field.m_attributes);
            result.append(" <");
            result.append(valueName.empty() ? festd::string_view{ "value" } : valueName);
            result += '>';
        }


        //! Aligns descriptions after the widest label, up to a limit.
        void AppendHelpRow(festd::pmr::string& result, const festd::string_view label, const uint32_t labelWidth,
                           const festd::string_view description)
        {
            const uint32_t column = Math::Min(labelWidth, kMaxHelpLabelWidth) + 2;
            result.append("  ");
            result.append(label);
            if (label.size() + 2 > column)
            {
                result += '\n';
                result.append(column + 2, ' ');
            }
            else
            {
                result.append(column - label.size(), ' ');
            }

            result.append(description);
            result += '\n';
        }


        void AppendOptionRows(festd::pmr::string& result, const Rtti::Type& type, const uint32_t labelWidth)
        {
            for (const Rtti::FieldInfo& field : type.m_fields)
            {
                if (!IsOptionField(field))
                    continue;

                festd::fixed_string label;
                AppendOptionLabel(label, field);
                AppendHelpRow(result, label, labelWidth, GetAttribute<Description>(field.m_attributes));
            }
        }


        [[nodiscard]] bool IsExtensionOf(const Rtti::Type& extension, const Rtti::Type& command)
        {
            if (!IsDerivedFrom(extension, Extension::TypeID))
                return false;

            const Rtti::Type* extendedType = FindTypeByName(GetAttribute<Extends>(extension.m_attributes));
            return extendedType != nullptr && IsDerivedFrom(command, extendedType->m_id);
        }


        [[nodiscard]] const Rtti::Type* FindChildType(const Rtti::Type& parent, const festd::string_view name)
        {
            const Rtti::Type* result = nullptr;
            for (const Rtti::Type& type : Rtti::TypeRegistry::GetTypes())
            {
                if (!IsDerivedFrom(type, Subcommand::TypeID) || !HasParent(type, parent) || !NameMatches(name, type))
                    continue;

                FE_Assert(result == nullptr, "Duplicate CLI subcommand name");
                result = &type;
            }

            return result;
        }
    } // namespace


    namespace Internal
    {
        struct ParserState final
        {
            ParserState(void* parser, const Rtti::Type& parserType, std::pmr::memory_resource* allocator,
                        const festd::span<const festd::string_view> commandLine)
                : m_parser(static_cast<Parser*>(parser))
                , m_allocator(allocator)
                , m_commandLine(commandLine)
            {
                FE_Assert(parser != nullptr);
                FE_Assert(allocator != nullptr);
                FE_Assert(IsDerivedFrom(parserType, Parser::TypeID));

                m_currentCommand = static_cast<Command*>(parser);
                m_currentCommand->m_cliType = &parserType;
                CreateExtensions(*m_currentCommand);
            }

            void SetError(const festd::string_view error)
            {
                if (!m_parser->m_error.empty())
                    return;

                m_parser->m_error = Str::Duplicate(error, m_allocator);
            }

            void SetUnexpectedArgumentError(const festd::string_view argument)
            {
                const festd::fixed_string error = Fmt::FixedFormat("Unexpected argument '{}'", argument);
                SetError(error);
            }

            [[nodiscard]] Command* Construct(const Rtti::Type& type) const
            {
                FE_Assert(type.m_defaultConstructor != nullptr, "CLI commands must be default constructible");
                void* storage = m_allocator->allocate(type.m_size, type.m_alignment);
                type.m_defaultConstructor(storage);

                auto* command = static_cast<Command*>(storage);
                command->m_cliType = &type;
                return command;
            }

            void CreateExtensions(Command& command) const
            {
                Command* last = &command;
                for (const Rtti::Type& type : Rtti::TypeRegistry::GetTypes())
                {
                    if (!IsExtensionOf(type, command.GetCliType()))
                        continue;

                    last->m_extension = Construct(type);
                    last = last->m_extension;
                }
            }

            //! Finds an option of the current command or of one of its extensions, and the object that stores it.
            [[nodiscard]] const Rtti::FieldInfo* FindOption(const festd::string_view name, Command*& owner) const
            {
                const Rtti::FieldInfo* result = nullptr;
                for (Command* command = m_currentCommand; command != nullptr; command = command->m_extension)
                {
                    for (const Rtti::FieldInfo& field : command->GetCliType().m_fields)
                    {
                        if (!IsOptionField(field) || !NameMatches(name, field))
                            continue;

                        FE_Assert(result == nullptr, "Duplicate CLI option name");
                        result = &field;
                        owner = command;
                    }
                }

                return result;
            }

            bool ParseOption(const uint32_t argumentIndex)
            {
                const festd::string_view argument = m_commandLine[argumentIndex];
                const char* separator = nullptr;
                for (uint32_t index = 2; index < argument.size(); ++index)
                {
                    if (argument.data()[index] == '=')
                    {
                        separator = argument.data() + index;
                        break;
                    }
                }

                const uint32_t nameSize =
                    separator ? static_cast<uint32_t>(separator - argument.data()) - 2 : argument.size() - 2;
                const festd::string_view name{ argument.data() + 2, nameSize };
                Command* owner = nullptr;
                const Rtti::FieldInfo* field = FindOption(name, owner);
                if (field == nullptr)
                {
                    const festd::fixed_string error = Fmt::FixedFormat("Unknown option '--{}'", name);
                    SetError(error);
                    return false;
                }

                if (field->m_type->m_id == Rtti::GetTypeID<Flag>())
                {
                    if (separator != nullptr)
                    {
                        const festd::fixed_string error = Fmt::FixedFormat("Flag '--{}' does not accept a value", name);
                        SetError(festd::string_view{ error });
                        return false;
                    }

                    auto value = field->Get<Flag>(owner);
                    if (value.m_value)
                    {
                        const festd::fixed_string error = Fmt::FixedFormat("Option '--{}' was specified more than once", name);
                        SetError(festd::string_view{ error });
                        return false;
                    }

                    value.m_value = true;
                    field->Set(owner, value);
                    return true;
                }

                auto value = field->Get<Option>(owner);
                if (value.m_hasValue)
                {
                    const festd::fixed_string error = Fmt::FixedFormat("Option '--{}' was specified more than once", name);
                    SetError(festd::string_view{ error });
                    return false;
                }

                if (separator != nullptr)
                {
                    value.m_value = festd::string_view{ separator + 1, argument.data() + argument.size() };
                }
                else
                {
                    if (argumentIndex + 1 >= m_commandLine.size() || m_commandLine[argumentIndex + 1].starts_with("--"))
                    {
                        const festd::fixed_string error = Fmt::FixedFormat("Option '--{}' requires a value", name);
                        SetError(festd::string_view{ error });
                        return false;
                    }

                    value.m_value = m_commandLine[++m_argumentIndex];
                }

                value.m_hasValue = true;
                field->Set(owner, value);
                return true;
            }

            bool ParseSubcommand(const festd::string_view argument)
            {
                const Rtti::Type* type = FindChildType(m_currentCommand->GetCliType(), argument);
                if (type == nullptr)
                {
                    SetUnexpectedArgumentError(argument);
                    return false;
                }

                Command* command = Construct(*type);
                CreateExtensions(*command);
                m_currentCommand->m_subcommand = command;
                m_currentCommand = command;
                return true;
            }

            void Run()
            {
                for (m_argumentIndex = 0; m_argumentIndex < m_commandLine.size(); ++m_argumentIndex)
                {
                    const festd::string_view argument = m_commandLine[m_argumentIndex];
                    if (argument == "--")
                    {
                        if (m_argumentIndex + 1 < m_commandLine.size())
                            SetUnexpectedArgumentError(m_commandLine[m_argumentIndex + 1]);
                        return;
                    }

                    if (argument.starts_with("--"))
                    {
                        if (argument.size() == 2 || !ParseOption(m_argumentIndex))
                            return;
                    }
                    else if (!ParseSubcommand(argument))
                    {
                        return;
                    }
                }
            }

            Parser* m_parser;
            std::pmr::memory_resource* m_allocator;
            festd::span<const festd::string_view> m_commandLine;
            Command* m_currentCommand;
            uint32_t m_argumentIndex = 0;
        };


        void Parse(void* parser, const Rtti::Type& parserType, std::pmr::memory_resource* allocator,
                   const festd::span<const festd::string_view> commandLine)
        {
            ParserState state{ parser, parserType, allocator, commandLine };
            state.Run();
        }
    } // namespace Internal


    bool Check(const festd::string_view argument)
    {
        const festd::span<const festd::string_view> args = GetArgs();
        for (const festd::string_view arg : args)
        {
            if (arg == argument)
                return true;
        }

        return false;
    }


    festd::optional<festd::string_view> GetValue(const festd::string_view argument)
    {
        const festd::span<const festd::string_view> args = GetArgs();
        for (uint32_t argIndex = 0; argIndex < args.size(); ++argIndex)
        {
            if (args[argIndex] == argument)
            {
                const uint32_t valueIndex = argIndex + 1;
                if (valueIndex < args.size())
                {
                    // Negative numbers such as "-1" or "-0.8,2" are values, not the next option.
                    const festd::string_view value = args[valueIndex];
                    const char second = value.size() > 1 ? value.data()[1] : '\0';
                    const bool isNegativeNumber = (second >= '0' && second <= '9') || second == '.';
                    if (!value.starts_with("-") || isNegativeNumber)
                        return value;
                }

                break;
            }
        }

        return festd::nullopt;
    }


    festd::pmr::string BuildHelp(std::pmr::memory_resource* allocator, const festd::string_view executableName,
                                 const Command& command)
    {
        festd::pmr::string result{ allocator };
        result.append("Usage: ");
        result.append(executableName);

        const Rtti::Type* commandPath[16];
        uint32_t commandPathSize = 0;
        const Rtti::Type* currentType = &command.GetCliType();
        while (currentType && IsDerivedFrom(*currentType, Subcommand::TypeID))
        {
            FE_Assert(commandPathSize < festd::size(commandPath));
            commandPath[commandPathSize++] = currentType;
            currentType = FindParentType(*currentType);
        }

        while (commandPathSize > 0)
        {
            result += ' ';
            AppendCommandName(result, *commandPath[--commandPathSize]);
        }

        festd::fixed_vector<const Rtti::Type*, kMaxHelpCommands> subcommands;
        for (const Rtti::Type& type : Rtti::TypeRegistry::GetTypes())
        {
            if (IsDerivedFrom(type, Subcommand::TypeID) && HasParent(type, command.GetCliType()))
                subcommands.push_back(&type);
        }

        // Commands are listed by name; there are few of them.
        for (uint32_t index = 1; index < subcommands.size(); ++index)
        {
            for (uint32_t current = index; current > 0 && IsCommandNameLess(*subcommands[current], *subcommands[current - 1]);
                 --current)
            {
                const Rtti::Type* previous = subcommands[current - 1];
                subcommands[current - 1] = subcommands[current];
                subcommands[current] = previous;
            }
        }

        bool hasOptions = false;
        uint32_t optionWidth = 0;
        for (const Command* current = &command; current != nullptr; current = current->m_extension)
        {
            for (const Rtti::FieldInfo& field : current->GetCliType().m_fields)
            {
                if (!IsOptionField(field))
                    continue;

                festd::fixed_string label;
                AppendOptionLabel(label, field);
                optionWidth = Math::Max(optionWidth, label.size());
                hasOptions = true;
            }
        }

        if (!subcommands.empty())
            result.append(" [command]");
        if (hasOptions)
            result.append(" [options]");
        result.append("\n");

        if (!subcommands.empty())
        {
            uint32_t commandWidth = 0;
            for (const Rtti::Type* type : subcommands)
            {
                festd::fixed_string name;
                AppendCommandName(name, *type);
                commandWidth = Math::Max(commandWidth, name.size());
            }

            result.append("\nCommands:\n");
            for (const Rtti::Type* type : subcommands)
            {
                festd::fixed_string name;
                AppendCommandName(name, *type);
                AppendHelpRow(result, name, commandWidth, GetAttribute<Description>(type->m_attributes));
            }
        }

        if (!hasOptions)
            return result;

        // Options of the command and of extensions without a description come first; a described extension is a section.
        result.append("\nOptions:\n");
        for (const Command* current = &command; current != nullptr; current = current->m_extension)
        {
            if (current == &command || GetAttribute<Description>(current->GetCliType().m_attributes).empty())
                AppendOptionRows(result, current->GetCliType(), optionWidth);
        }

        for (const Command* current = command.m_extension; current != nullptr; current = current->m_extension)
        {
            const festd::string_view section = GetAttribute<Description>(current->GetCliType().m_attributes);
            if (section.empty())
                continue;

            result.append("\n");
            result.append(section);
            result.append(":\n");
            AppendOptionRows(result, current->GetCliType(), optionWidth);
        }

        return result;
    }
} // namespace FE::Cli
