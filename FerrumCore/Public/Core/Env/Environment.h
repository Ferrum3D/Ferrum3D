#pragma once
#include <Core/Base/BaseMath.h>
#include <Core/Base/BaseTypes.h>
#include <Core/Base/Hash.h>
#include <Core/RTTI/RTTI.h>

namespace FE::Memory
{
    //! @brief Type of global static allocator.
    enum class StaticAllocatorType : uint32_t
    {
        kDefault, //!< Default global heap allocator, can also be obtained with `std::pmr::get_default_resource()`.
        kVirtual, //!< Allocates virtual memory directly from the OS.
        kLinear,  //!< Global linear allocator, the allocated memory will be freed only upon process termination.
    };
} // namespace FE::Memory


namespace FE::Env
{
    //! @brief A shared string with fast equality comparison that is never deallocated.
    struct Name final
    {
        //! @brief The stored string of a name with its hash and size.
        struct Record final
        {
            uint64_t m_hash; // 64-bit hash of the string.
            uint16_t m_size; // Size of the string in bytes.
            char m_data[1];  // Actual string is longer, but starts here.
        };

        Name() = default;

        explicit Name(std::string_view str);

        Name(const char* data, const uint32_t length)
            : Name(std::string_view{ data, length ? length : __builtin_strlen(data) })
        {
        }

        template<uint32_t TSize>
        Name(const char (&data)[TSize])
            : Name(std::string_view{ data, __builtin_strlen(data) })
        {
        }

        //! @brief Find a name without adding it to the name table.
        //!
        //! @return True if a name with this text was created before.
        [[nodiscard]] static bool TryGetExisting(std::string_view str, Name& result);

        //! @brief Create a name from a value returned by GetHandle in the same process.
        [[nodiscard]] static Name CreateFromHandle(const uint32_t handle)
        {
            Name name;
            name.m_handle = handle;
            return name;
        }

        //! @brief Get the record of the string in the name table.
        [[nodiscard]] const Record* GetRecord() const;

        //! @brief Get the index that identifies the name in the current process. Do not store it on disk.
        [[nodiscard]] uint32_t GetHandle() const
        {
            return m_handle;
        }

        //! @brief Get the hash of the string. It is stored with the string and does not have to be calculated.
        [[nodiscard]] uint64_t GetHash() const
        {
            constexpr uint64_t kEmptyStringHash = CompileTimeHash("", 0);
            return IsValid() ? GetRecord()->m_hash : kEmptyStringHash;
        }

        //! @brief Check if the name was initialized with a string.
        [[nodiscard]] bool IsValid() const
        {
            return m_handle != kInvalidIndex;
        }

        //! @brief Get the length of the string in bytes.
        [[nodiscard]] uint32_t size() const
        {
            return IsValid() ? GetRecord()->m_size : 0;
        }

        //! @brief Get the null-terminated string. It stays valid until the process exits.
        [[nodiscard]] const char* c_str() const
        {
            return IsValid() ? GetRecord()->m_data : nullptr;
        }

        //! @brief Compare the characters of the name with a null-terminated string.
        [[nodiscard]] int32_t compare(const char* s) const
        {
            const Record* record = GetRecord();
            return strncmp(record->m_data, s, record->m_size);
        }

        explicit operator bool() const
        {
            return IsValid();
        }

        explicit operator festd::ascii_view() const
        {
            const Record* record = GetRecord();
            return record ? festd::ascii_view{ record->m_data, record->m_size } : festd::ascii_view{};
        }

        friend bool operator==(const Name lhs, const Name rhs)
        {
            return lhs.m_handle == rhs.m_handle;
        }
        friend bool operator!=(const Name lhs, const Name rhs)
        {
            return lhs.m_handle != rhs.m_handle;
        }

        friend bool operator==(const Name lhs, const char* rhs)
        {
            return lhs.compare(rhs) == 0;
        }
        friend bool operator!=(const Name lhs, const char* rhs)
        {
            return lhs.compare(rhs) != 0;
        }
        friend bool operator<(const Name lhs, const char* rhs)
        {
            return lhs.compare(rhs) < 0;
        }
        friend bool operator>(const Name lhs, const char* rhs)
        {
            return lhs.compare(rhs) > 0;
        }
        friend bool operator<=(const Name lhs, const char* rhs)
        {
            return lhs.compare(rhs) <= 0;
        }
        friend bool operator>=(const Name lhs, const char* rhs)
        {
            return lhs.compare(rhs) >= 0;
        }

        friend bool operator==(const char* lhs, const Name rhs)
        {
            return rhs.compare(lhs) == 0;
        }
        friend bool operator!=(const char* lhs, const Name rhs)
        {
            return rhs.compare(lhs) != 0;
        }
        friend bool operator<(const char* lhs, const Name rhs)
        {
            return rhs.compare(lhs) > 0;
        }
        friend bool operator>(const char* lhs, const Name rhs)
        {
            return rhs.compare(lhs) < 0;
        }
        friend bool operator<=(const char* lhs, const Name rhs)
        {
            return rhs.compare(lhs) >= 0;
        }
        friend bool operator>=(const char* lhs, const Name rhs)
        {
            return rhs.compare(lhs) <= 0;
        }

        static const Name kEmpty;

    private:
        uint32_t m_handle = kInvalidIndex;
    };

    inline const Name Name::kEmpty;


    //! @brief Kinds of application that code can be restricted to.
    //!
    //! Code exists in every executable that links it, which does not tell whether the executable needs it. Features that only
    //! some applications use, such as editor-only pipelines, check the current domain instead.
    enum class DomainFlags : uint32_t
    {
        kNone = 0,
        kRuntime = 1 << 0,
        kEditor = 1 << 1,
    };

    FE_ENUM_OPERATORS(DomainFlags);


    //! @brief Describes the application that uses the engine.
    struct ApplicationInfo final
    {
        const char* m_name = nullptr;
        DomainFlags m_domains = DomainFlags::kRuntime;
    };

    //! @brief Initialize the environment. Call it once at the entry point before using anything that depends on the application.
    //!
    //! @param info The description of the application.
    //! @param argc The number of command line arguments passed to `main`.
    //! @param argv The arguments passed to `main`. They are not copied and must stay valid.
    void Init(const ApplicationInfo& info, int32_t argc, const char** argv);

    //! @brief Release the resources acquired by Init. Call it before returning from `main`.
    void Shutdown();

    //! @brief Get the application description passed to Init.
    const ApplicationInfo& GetApplicationInfo();

    //! @brief Get an allocator for objects that live until the process exits.
    std::pmr::memory_resource* GetStaticAllocator(Memory::StaticAllocatorType type);
} // namespace FE::Env

FE_RTTI_Reflect(FE::Env::Name, "99D46840-914F-44E0-8D0E-9C6F24928015");

template<>
struct eastl::hash<FE::Env::Name>
{
    size_t operator()(const FE::Env::Name name) const
    {
        return name.GetHash();
    }
};
