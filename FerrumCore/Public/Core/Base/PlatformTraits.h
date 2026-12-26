#pragma once

#if defined _WIN32 || defined _WIN64 || defined _WINDOWS
//! @brief Set to 1 when compiling for Windows.
#    define FE_PLATFORM_WINDOWS 1

//! @brief The file extension of dynamic libraries on the target platform.
#    define FE_DLL_EXTENSION ".dll"
//! @brief The file extension of executables on the target platform.
#    define FE_EXE_EXTENSION ".exe"

//! @brief Reverse the byte order of a 16-bit integer.
#    define FE_BYTE_SWAP_UINT16(value) _byteswap_ushort(value)
//! @brief Reverse the byte order of a 32-bit integer.
#    define FE_BYTE_SWAP_UINT32(value) _byteswap_ulong(value)
//! @brief Reverse the byte order of a 64-bit integer.
#    define FE_BYTE_SWAP_UINT64(value) _byteswap_uint64(value)

//! @brief Export a symbol from a dynamic library.
#    define FE_DLL_EXPORT __declspec(dllexport)
//! @brief Import a symbol from a dynamic library.
#    define FE_DLL_IMPORT __declspec(dllimport)
#elif defined __linux__
#    define FE_PLATFORM_LINUX 1

#    define FE_DLL_EXTENSION ".so"
#    define FE_EXE_EXTENSION ""

#    define FE_BYTE_SWAP_UINT16(value) __builtin_bswap16(value)
#    define FE_BYTE_SWAP_UINT32(value) __builtin_bswap32(value)
#    define FE_BYTE_SWAP_UINT64(value) __builtin_bswap64(value)

#    define FE_DLL_EXPORT __attribute__((visibility("default")))
#    define FE_DLL_IMPORT __attribute__((visibility("default")))
#else
#    error Unsupported platform
#endif
