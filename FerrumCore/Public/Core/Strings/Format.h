#pragma once
#include <Core/Base/Base.h>
#include <concepts>
#include <festd/string.h>
#include <string_view>
#include <type_traits>

namespace FE::Fmt
{
    //! @brief Alignment of a formatted value within its field width.
    enum class Align : uint8_t
    {
        kDefault, //!< Left for strings, characters and booleans, right for numbers and pointers.
        kLeft,
        kRight,
        kCenter,
    };


    //! @brief Sign display mode of a formatted number.
    enum class Sign : uint8_t
    {
        kMinus, //!< Only negative numbers have a sign.
        kPlus,  //!< Non-negative numbers have a leading plus sign.
        kSpace, //!< Non-negative numbers have a leading space.
    };


    //! @brief Optional features of the standard format specification that a formatter supports.
    enum class SpecFeatures : uint32_t
    {
        kNone = 0,
        kSign = 1 << 0,
        kAlternate = 1 << 1,
        kZeroPad = 1 << 2,
        kPrecision = 1 << 3,
        kNumeric = kSign | kAlternate | kZeroPad,
        kAll = kNumeric | kPrecision,
    };

    FE_ENUM_OPERATORS(SpecFeatures);


    //! @brief Standard format specification: `[[fill]align][sign][#][0][width][.precision][type]`.
    //!
    //! Width and precision can also be nested replacement fields, `{}` or `{n}`, that name an integer argument.
    //! FormatContext::Resolve replaces them with the values of the arguments.
    struct FormatSpec final
    {
        static constexpr uint32_t kNoPrecision = Constants::kMaxU32;
        static constexpr uint32_t kNoArgument = Constants::kMaxU32;

        //! @brief Check if the precision was specified.
        [[nodiscard]] bool HasPrecision() const
        {
            return m_precision != kNoPrecision;
        }

        //! @brief Check if the width or the precision is taken from an argument.
        [[nodiscard]] bool HasDynamicArguments() const
        {
            return m_widthArgIndex != kNoArgument || m_precisionArgIndex != kNoArgument;
        }

        uint32_t m_width = 0;
        uint32_t m_precision = kNoPrecision;
        uint32_t m_widthArgIndex = kNoArgument;
        uint32_t m_precisionArgIndex = kNoArgument;
        char m_fill[4] = { ' ' }; // A single UTF-8 encoded codepoint.
        uint8_t m_fillSize = 1;
        Align m_align = Align::kDefault;
        Sign m_sign = Sign::kMinus;
        bool m_alternate = false;
        bool m_zeroPad = false;
        char m_type = '\0'; // Presentation type, zero if not specified.
    };


    //! @brief Output that formatters write to.
    //!
    //! Formatted text is written to a contiguous region. When the region is full, the owner of the buffer either grows it
    //! or flushes it to the destination. If the destination can't take more text, the rest of the output is dropped.
    struct OutputBuffer
    {
        OutputBuffer(const OutputBuffer&) = delete;
        OutputBuffer& operator=(const OutputBuffer&) = delete;

        void Append(const char* data, const uint32_t size)
        {
            if (size <= m_capacity - m_size) [[likely]]
            {
                memcpy(m_data + m_size, data, size);
                m_size += size;
                return;
            }

            AppendSlow(data, size);
        }

        void Append(const festd::string_view text)
        {
            Append(text.data(), text.size());
        }

        void Append(const char c)
        {
            if (m_size == m_capacity) [[unlikely]]
            {
                AppendSlow(&c, 1);
                return;
            }

            m_data[m_size++] = c;
        }

        //! @brief Append `count` copies of an ASCII character.
        void Append(const uint32_t count, const char c)
        {
            if (count <= m_capacity - m_size) [[likely]]
            {
                memset(m_data + m_size, c, count);
                m_size += count;
                return;
            }

            AppendFillSlow(count, c);
        }

    protected:
        //! @brief Make room in a full buffer: enlarge it to at least `requiredCapacity` or flush it and reset the size.
        using GrowFunc = void (*)(OutputBuffer& buffer, uint32_t requiredCapacity);

        OutputBuffer(char* data, const uint32_t capacity, const GrowFunc grow)
            : m_data(data)
            , m_capacity(capacity)
            , m_grow(grow)
        {
        }

        ~OutputBuffer() = default;

        char* m_data = nullptr;
        uint32_t m_size = 0;
        uint32_t m_capacity = 0;
        GrowFunc m_grow = nullptr;

    private:
        void AppendSlow(const char* data, uint32_t size);
        void AppendFillSlow(uint32_t count, char c);
    };


    namespace Internal
    {
        struct FormatArg;
    }


    //! @brief Format string parsing state passed to `ValueFormatter<T>::Parse`.
    //!
    //! The range starts right after the `:` of a replacement field, or at its closing `}` if the field has no format
    //! specification. `Parse` consumes the specification and returns the position of the closing `}`.
    struct ParseContext final
    {
        ParseContext(festd::string_view fmt, uint32_t argCount);

        //! @brief Get the current position in the format string.
        [[nodiscard]] const char* begin() const
        {
            return m_begin;
        }

        //! @brief Get the end of the format string.
        [[nodiscard]] const char* end() const
        {
            return m_end;
        }

        //! @brief Set the current position in the format string.
        void AdvanceTo(const char* position)
        {
            m_begin = position;
        }

        //! @brief Get the index of the next argument in automatic indexing mode, e.g. for a nested `{}` width.
        uint32_t NextArgIndex();

        //! @brief Validate the index of an explicitly numbered argument, e.g. for a nested `{1}` width.
        uint32_t CheckArgIndex(uint32_t index);

        //! @brief Report an invalid format string. Formatting stops at the current replacement field.
        void ReportError(const char* message);

        //! @brief Check if an error was reported.
        [[nodiscard]] bool HasError() const
        {
            return m_hasError;
        }

    private:
        enum class Indexing : uint8_t
        {
            kUndetermined,
            kAutomatic,
            kManual,
        };

        const char* m_begin = nullptr;
        const char* m_end = nullptr;
        uint32_t m_argCount = 0;
        uint32_t m_nextArgIndex = 0;
        Indexing m_indexing = Indexing::kUndetermined;
        bool m_hasError = false;
    };


    //! @brief Formatting state passed to `ValueFormatter<T>::Format`.
    struct FormatContext final
    {
        FormatContext(OutputBuffer& output, const Internal::FormatArg* args, const uint32_t argCount)
            : m_output(&output)
            , m_args(args)
            , m_argCount(argCount)
        {
        }

        //! @brief Get the buffer to write the formatted text to.
        [[nodiscard]] OutputBuffer& Out() const
        {
            return *m_output;
        }

        //! @brief Replace the dynamic width and precision of a specification with the values of their arguments.
        [[nodiscard]] FormatSpec Resolve(const FormatSpec& spec) const
        {
            if (!spec.HasDynamicArguments())
                return spec;

            return ResolveDynamic(spec);
        }

    private:
        [[nodiscard]] FormatSpec ResolveDynamic(const FormatSpec& spec) const;
        [[nodiscard]] uint32_t GetSizeArgument(uint32_t index) const;

        OutputBuffer* m_output = nullptr;
        const Internal::FormatArg* m_args = nullptr;
        uint32_t m_argCount = 0;
    };


    //! @brief Parse a standard format specification.
    //!
    //! @param ctx             The parse context positioned at the start of the specification.
    //! @param spec            The specification to fill.
    //! @param allowedFeatures The optional specification features the caller supports, others are reported as errors.
    //! @param allowedTypes    The presentation types the caller supports or nullptr to accept any type.
    //!
    //! @return The position of the closing `}` or where parsing stopped on error.
    const char* ParseFormatSpec(ParseContext& ctx, FormatSpec& spec, SpecFeatures allowedFeatures = SpecFeatures::kAll,
                                const char* allowedTypes = nullptr);


    //! @brief Parse the `[[fill]align][width]` prefix of a format specification.
    //!
    //! Formatters with their own presentation syntax use it to support padding, the rest of the specification is theirs.
    //!
    //! @return The position after the width.
    const char* ParsePaddingSpec(ParseContext& ctx, FormatSpec& spec);


    //! @brief Write text padded to the width of a resolved specification with its fill character and alignment.
    //!
    //! The width of the text is measured in codepoints.
    void WritePadded(OutputBuffer& output, festd::string_view text, const FormatSpec& spec, Align defaultAlign = Align::kLeft);


    namespace Internal
    {
        using WriteFieldFunc = void (*)(OutputBuffer& output, const void* context);

        void WritePaddedField(OutputBuffer& output, const FormatSpec& spec, Align defaultAlign, WriteFieldFunc write,
                              const void* context);
    } // namespace Internal


    //! @brief Write text of unknown length padded to the width of a resolved specification, without a temporary buffer.
    //!
    //! If the specification has a width, `write` is called twice: first to measure the text, then to output it.
    //!
    //! @param write A function that takes `OutputBuffer&` and writes the same text on every call.
    template<class TFunc>
    void WritePaddedWith(OutputBuffer& output, const FormatSpec& spec, const Align defaultAlign, const TFunc& write)
    {
        if (spec.m_width == 0)
        {
            write(output);
            return;
        }

        const Internal::WriteFieldFunc writeField = [](OutputBuffer& buffer, const void* context) {
            (*static_cast<const TFunc*>(context))(buffer);
        };

        Internal::WritePaddedField(output, spec, defaultAlign, writeField, &write);
    }


    //! @brief Formats values of type T.
    //!
    //! A specialization declares:
    //!   - `const char* Parse(ParseContext& ctx)` (optional): parses the format specification of a replacement field and
    //!     returns the position of its closing `}`. Without it the type accepts no format specification.
    //!   - `void Format(const T& value, FormatContext& ctx) const`: writes the value to `ctx.Out()`.
    //!
    //! A formatter can reuse another one by deriving from it, e.g. types that format as text derive from
    //! `ValueFormatter<festd::string_view>` and get its fill, alignment, width and precision support.
    //!
    //! The primary template is only declared for types without a formatter. Formatting such a type fails to compile.
    template<class T>
    struct ValueFormatter
    {
        using UnsupportedTypeTag = void;
    };


    template<>
    struct ValueFormatter<festd::string_view>
    {
        //! @brief Parse the format specification.
        //!
        //! @return The position of the closing `}`.
        const char* Parse(ParseContext& ctx);

        //! @brief Write the formatted value to FormatContext::Out.
        void Format(festd::string_view value, FormatContext& ctx) const;

        FormatSpec m_spec;
    };


    template<>
    struct ValueFormatter<std::string_view> : public ValueFormatter<festd::string_view>
    {
        void Format(const std::string_view value, FormatContext& ctx) const
        {
            const festd::string_view text{ value.data(), static_cast<uint32_t>(value.size()) };
            ValueFormatter<festd::string_view>::Format(text, ctx);
        }
    };


    template<>
    struct ValueFormatter<const char*> : public ValueFormatter<festd::string_view>
    {
        void Format(const char* value, FormatContext& ctx) const
        {
            FE_Assert(value != nullptr, "Can't format a null C string");
            if (value == nullptr)
                return;

            ValueFormatter<festd::string_view>::Format(festd::string_view{ value, ASCII::Length(value) }, ctx);
        }
    };


    template<>
    struct ValueFormatter<char*> : public ValueFormatter<const char*>
    {
    };


    template<size_t TSize>
    struct ValueFormatter<char[TSize]> : public ValueFormatter<festd::string_view>
    {
        void Format(const char (&value)[TSize], FormatContext& ctx) const
        {
            const uint32_t length = static_cast<uint32_t>(strnlen(value, TSize));
            ValueFormatter<festd::string_view>::Format(festd::string_view{ value, length }, ctx);
        }
    };


    //! @brief Formats all `festd` strings and the types convertible to `festd::string_view`.
    template<class T>
        requires std::is_class_v<T> && std::convertible_to<const T&, festd::string_view>
    struct ValueFormatter<T> : public ValueFormatter<festd::string_view>
    {
        void Format(const T& value, FormatContext& ctx) const
        {
            ValueFormatter<festd::string_view>::Format(festd::string_view{ value }, ctx);
        }
    };


    template<>
    struct ValueFormatter<Env::Name> : public ValueFormatter<festd::string_view>
    {
        void Format(const Env::Name& value, FormatContext& ctx) const
        {
            if (!value.IsValid())
            {
                ValueFormatter<festd::string_view>::Format(festd::string_view{}, ctx);
                return;
            }

            ValueFormatter<festd::string_view>::Format(festd::string_view{ value.c_str(), value.size() }, ctx);
        }
    };


    template<>
    struct ValueFormatter<char>
    {
        const char* Parse(ParseContext& ctx);
        void Format(char value, FormatContext& ctx) const;

        FormatSpec m_spec;
    };


    template<>
    struct ValueFormatter<bool>
    {
        const char* Parse(ParseContext& ctx);
        void Format(bool value, FormatContext& ctx) const;

        FormatSpec m_spec;
    };


    namespace Internal
    {
        template<class T>
        concept FormattableInteger = std::integral<T> && !std::same_as<T, bool> && !std::same_as<T, char>
            && !std::same_as<T, wchar_t> && !std::same_as<T, char8_t> && !std::same_as<T, char16_t> && !std::same_as<T, char32_t>;


        struct IntegerFormatterBase
        {
            const char* Parse(ParseContext& ctx);
            void FormatSigned(int64_t value, FormatContext& ctx) const;
            void FormatUnsigned(uint64_t value, FormatContext& ctx) const;

            FormatSpec m_spec;
        };
    } // namespace Internal


    template<Internal::FormattableInteger TInt>
    struct ValueFormatter<TInt> : public Internal::IntegerFormatterBase
    {
        void Format(const TInt value, FormatContext& ctx) const
        {
            if constexpr (std::is_signed_v<TInt>)
                FormatSigned(value, ctx);
            else
                FormatUnsigned(value, ctx);
        }
    };


    template<>
    struct ValueFormatter<double>
    {
        const char* Parse(ParseContext& ctx);
        void Format(double value, FormatContext& ctx) const;

        FormatSpec m_spec;
    };


    template<>
    struct ValueFormatter<float>
    {
        const char* Parse(ParseContext& ctx);
        void Format(float value, FormatContext& ctx) const;

        FormatSpec m_spec;
    };


    template<>
    struct ValueFormatter<long double> : public ValueFormatter<double>
    {
        void Format(const long double value, FormatContext& ctx) const
        {
            ValueFormatter<double>::Format(static_cast<double>(value), ctx);
        }
    };


    template<>
    struct ValueFormatter<const void*>
    {
        const char* Parse(ParseContext& ctx);
        void Format(const void* value, FormatContext& ctx) const;

        FormatSpec m_spec;
    };


    template<class T>
        requires std::is_object_v<T> || std::is_void_v<T>
    struct ValueFormatter<T*> : public ValueFormatter<const void*>
    {
        void Format(const T* value, FormatContext& ctx) const
        {
            ValueFormatter<const void*>::Format(static_cast<const void*>(value), ctx);
        }
    };


    template<>
    struct ValueFormatter<std::nullptr_t> : public ValueFormatter<const void*>
    {
        void Format(std::nullptr_t, FormatContext& ctx) const
        {
            ValueFormatter<const void*>::Format(nullptr, ctx);
        }
    };


    //! @brief Formats UUIDs as `XXXXXXXX-XXXX-XXXX-XXXX-XXXXXXXXXXXX`, the `x` presentation type uses lowercase digits.
    template<>
    struct ValueFormatter<Uuid>
    {
        const char* Parse(ParseContext& ctx);
        void Format(const Uuid& value, FormatContext& ctx) const;

        FormatSpec m_spec;
    };


    namespace Internal
    {
        template<class T>
        concept HasValueFormatter = !requires { typename ValueFormatter<T>::UnsupportedTypeTag; };


        template<class T>
        concept HasFormatMethod =
            requires(const ValueFormatter<T>& formatter, const T& value, FormatContext& ctx) { formatter.Format(value, ctx); };


        template<class T>
        concept HasAnyParseMethod = requires(ValueFormatter<T>& formatter, ParseContext& ctx) { formatter.Parse(ctx); };


        template<class T>
        concept HasParseMethod = requires(ValueFormatter<T>& formatter, ParseContext& ctx) {
            { formatter.Parse(ctx) } -> std::same_as<const char*>;
        };
    } // namespace Internal


    //! @brief Check if values of type T can be passed to the formatting functions.
    template<class T>
    concept Formattable = Internal::HasValueFormatter<std::remove_cvref_t<T>> && Internal::HasFormatMethod<std::remove_cvref_t<T>>
        && std::default_initializable<ValueFormatter<std::remove_cvref_t<T>>>;


    namespace Internal
    {
        struct FormatArg final
        {
            using FormatFunc = bool (*)(const void* value, ParseContext& parseCtx, FormatContext& formatCtx);

            template<class T>
            static FormatArg Create(const T& value);

            const void* m_value = nullptr;
            FormatFunc m_format = nullptr;
            int8_t m_integerSize = 0; // The size of an integer argument in bytes, negative if signed, zero for other types.
        };


        //! @brief Check that the format specification ends at a closing brace once a formatter has parsed it.
        bool FinishParse(ParseContext& ctx);


        template<class T>
        bool FormatValue(const void* value, ParseContext& parseCtx, FormatContext& formatCtx)
        {
            ValueFormatter<T> formatter;
            if constexpr (HasParseMethod<T>)
                parseCtx.AdvanceTo(formatter.Parse(parseCtx));

            if (!FinishParse(parseCtx))
                return false;

            formatter.Format(*static_cast<const T*>(value), formatCtx);
            return true;
        }


        template<class T>
        FormatArg FormatArg::Create(const T& value)
        {
            using ValueType = std::remove_cv_t<T>;

            FormatArg arg;
            arg.m_value = &value;
            arg.m_format = &FormatValue<ValueType>;
            if constexpr (FormattableInteger<ValueType>)
            {
                constexpr int8_t kSize = static_cast<int8_t>(sizeof(ValueType));
                arg.m_integerSize = std::is_signed_v<ValueType> ? -kSize : kSize;
            }

            return arg;
        }


        //! @brief Emit a readable compile error for a type that can't be formatted.
        //!
        //! The error is reported here rather than deep inside the formatting machinery, so the first compiler message is the
        //! static_assert text and the next one names the instantiation with the offending type.
        template<class T>
        consteval bool CheckFormattable()
        {
            static_assert(
                !std::is_enum_v<T> || HasValueFormatter<T>,
                "Fmt: enums are not formattable, convert the value with festd::to_underlying or specialize "
                "FE::Fmt::ValueFormatter<T> (T is the template argument of the CheckFormattable<T> instantiation below)");
            static_assert(std::is_enum_v<T> || HasValueFormatter<T>,
                          "Fmt: format argument type T has no FE::Fmt::ValueFormatter<T> specialization "
                          "(T is the template argument of the CheckFormattable<T> instantiation below)");
            static_assert(!HasValueFormatter<T> || HasFormatMethod<T>,
                          "Fmt: FE::Fmt::ValueFormatter<T> must declare 'void Format(const T& value, FormatContext& ctx) const'");
            static_assert(!HasAnyParseMethod<T> || HasParseMethod<T>,
                          "Fmt: FE::Fmt::ValueFormatter<T>::Parse must be declared as 'const char* Parse(ParseContext& ctx)'");
            static_assert(!HasValueFormatter<T> || std::default_initializable<ValueFormatter<T>>,
                          "Fmt: FE::Fmt::ValueFormatter<T> must be default constructible");
            return Formattable<T> && (!HasAnyParseMethod<T> || HasParseMethod<T>);
        }


        template<class T>
        concept StringOutputTarget = requires(T& string, const uint32_t size) {
            string.resize_uninitialized(size);
            string.reserve(size);
            { string.data() } -> std::same_as<char*>;
            { string.size() } -> std::convertible_to<uint32_t>;
            { string.capacity() } -> std::convertible_to<uint32_t>;
        };


        template<class T>
        concept AppendOutputTarget = requires(T& target, const char* data, const uint32_t size) { target.append(data, size); };


        //! @brief Writes directly into the spare capacity of a string and grows it on demand.
        template<class TString>
        struct StringOutputBuffer final : public OutputBuffer
        {
            explicit StringOutputBuffer(TString& string)
                : OutputBuffer(nullptr, 0, &Grow)
                , m_string(&string)
                , m_initialSize(string.size())
            {
                m_data = string.data() + m_initialSize;
                m_capacity = string.capacity() - m_initialSize;
            }

            void Finish()
            {
                m_string->resize_uninitialized(m_initialSize + m_size);
            }

        private:
            static void Grow(OutputBuffer& buffer, const uint32_t requiredCapacity)
            {
                auto& self = static_cast<StringOutputBuffer&>(buffer);
                TString& string = *self.m_string;
                string.resize_uninitialized(self.m_initialSize + self.m_size);
                string.reserve(self.m_initialSize + requiredCapacity);

                self.m_data = string.data() + self.m_initialSize;
                self.m_capacity = string.capacity() - self.m_initialSize;
            }

            TString* m_string = nullptr;
            uint32_t m_initialSize = 0;
        };


        //! @brief Collects output in a stack buffer and flushes it to a target that provides `append(const char*, uint32_t)`.
        template<class TTarget>
        struct FlushingOutputBuffer final : public OutputBuffer
        {
            explicit FlushingOutputBuffer(TTarget& target)
                : OutputBuffer(m_storage, sizeof(m_storage), &Grow)
                , m_target(&target)
            {
            }

            void Finish()
            {
                if (m_size > 0)
                    m_target->append(m_data, m_size);

                m_size = 0;
            }

        private:
            static void Grow(OutputBuffer& buffer, uint32_t)
            {
                static_cast<FlushingOutputBuffer&>(buffer).Finish();
            }

            TTarget* m_target = nullptr;
            char m_storage[256];
        };


        template<class TBuffer>
        using OutputBufferFor =
            std::conditional_t<StringOutputTarget<TBuffer>, StringOutputBuffer<TBuffer>, FlushingOutputBuffer<TBuffer>>;


        void VFormat(OutputBuffer& output, festd::string_view fmt, const FormatArg* args, uint32_t argCount);
    } // namespace Internal


    //! @brief Format arguments and append the result to a buffer.
    //!
    //! The buffer is a `festd` string or a type with an `append(const char*, uint32_t)` member. The buffer must not be
    //! passed as one of the arguments.
    template<class TBuffer, class... TArgs>
    void FormatTo(TBuffer& buffer, const festd::string_view fmt, const TArgs&... args)
    {
        static_assert(Internal::StringOutputTarget<TBuffer> || Internal::AppendOutputTarget<TBuffer>,
                      "Fmt::FormatTo: the buffer must be a festd string or provide 'append(const char* data, uint32_t size)'");

        constexpr uint32_t kFormattableCount = (0 + ... + uint32_t{ Internal::CheckFormattable<std::remove_cvref_t<TArgs>>() });
        if constexpr (kFormattableCount == sizeof...(TArgs))
        {
            const Internal::FormatArg formatArgs[sizeof...(TArgs) + 1] = { Internal::FormatArg::Create(args)... };
            Internal::OutputBufferFor<TBuffer> output{ buffer };
            Internal::VFormat(output, fmt, formatArgs, sizeof...(TArgs));
            output.Finish();
        }
    }


    //! @brief Format arguments and return the result as a dynamically allocated string.
    //!
    //! Replacement fields have the form `{[index][:specification]}`, e.g. `Fmt::Format("{} {:08x}", name, hash)`. Use FixedFormat
    //! or FormatTo to avoid the allocation.
    template<class... TArgs>
    festd::string Format(const festd::string_view fmt, const TArgs&... args)
    {
        festd::string buffer;
        FormatTo(buffer, fmt, args...);
        return buffer;
    }


    //! @brief Format arguments and return the result as a string with a fixed capacity.
    //!
    //! @tparam TSize The capacity of the string in bytes.
    template<uint32_t TSize, class... TArgs>
    festd::basic_fixed_string<TSize> FixedFormatSized(const festd::string_view fmt, const TArgs&... args)
    {
        festd::basic_fixed_string<TSize> buffer;
        FormatTo(buffer, fmt, args...);
        return buffer;
    }


    //! @brief Format arguments and return the result as a string with the default fixed capacity. Does not allocate memory.
    template<class... TArgs>
    festd::fixed_string FixedFormat(const festd::string_view fmt, const TArgs&... args)
    {
        festd::fixed_string buffer;
        FormatTo(buffer, fmt, args...);
        return buffer;
    }


    //! @brief Format arguments and create an Env::Name from the result.
    //!
    //! Names are never freed, do not use it for an unbounded number of different strings.
    template<class... TArgs>
    Env::Name FormatName(const festd::string_view fmt, const TArgs&... args)
    {
        return Env::Name{ FixedFormat(fmt, args...) };
    }
} // namespace FE::Fmt
