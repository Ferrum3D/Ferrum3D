#pragma once
#include <festd/string.h>

namespace FE
{
    namespace Platform
    {
        //! @brief A handle to a loaded dynamic library.
        struct ModuleHandle : TypedHandle<ModuleHandle, uintptr_t, 0>
        {
        };


        //! @brief Load a dynamic library.
        //!
        //! @return The handle of the library, invalid if it could not be loaded.
        ModuleHandle LoadModule(festd::string_view fullPath);

        //! @brief Unload a dynamic library.
        //!
        //! @return True if the library was unloaded.
        bool UnloadModule(ModuleHandle moduleHandle);

        //! @brief Find an exported symbol of a dynamic library.
        //!
        //! @return The address of the symbol or nullptr if there is none.
        void* FindModuleSymbol(ModuleHandle moduleHandle, const char* symbolName);
    } // namespace Platform


    //! @brief Loads a dynamic library and unloads it in the destructor.
    struct LibraryLoader final
    {
        LibraryLoader() = default;
        LibraryLoader(festd::string_view libraryName);

        //! @brief Load a library. The previously loaded one is released first, even if loading fails.
        //!
        //! @return False if the library could not be loaded.
        bool Load(const festd::string_view libraryName)
        {
            Release();

            m_handle = Platform::LoadModule(libraryName);
            return m_handle.IsValid();
        }

        LibraryLoader(LibraryLoader&& other) noexcept
        {
            m_handle = other.m_handle;
            other.m_handle.Reset();
        }

        LibraryLoader& operator=(LibraryLoader&& other) noexcept
        {
            Release();

            m_handle = other.m_handle;
            other.m_handle.Reset();

            return *this;
        }

        //! @brief Get the handle of the loaded library.
        Platform::ModuleHandle GetHandle() const
        {
            return m_handle;
        }

        ~LibraryLoader()
        {
            Release();
        }

        //! @brief Find an exported function and cast it to the function pointer type `T`.
        //!
        //! @return The function or nullptr if there is none.
        template<class T>
        [[nodiscard]] T FindFunction(const char* functionName) const
        {
            return reinterpret_cast<T>(Platform::FindModuleSymbol(m_handle, functionName));
        }

        explicit operator bool() const noexcept
        {
            return m_handle.IsValid();
        }

    private:
        Platform::ModuleHandle m_handle;

        LibraryLoader(const LibraryLoader&) = delete;
        LibraryLoader& operator=(const LibraryLoader&) = delete;

        void Release();
    };
} // namespace FE
