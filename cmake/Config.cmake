if (CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    set(FE_COMPILER_CLANG ON)
elseif (CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    set(FE_COMPILER_GCC ON)
elseif (CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
    set(FE_COMPILER_MSVC ON)
endif()

set(CMAKE_DEBUG_POSTFIX "")

if (WIN32)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
    add_compile_definitions(_SILENCE_ALL_CXX17_DEPRECATION_WARNINGS)
    add_compile_definitions(_ENABLE_EXTENDED_ALIGNED_STORAGE)
    set(CMAKE_USE_WIN32_THREADS_INIT ON)
endif()

if (FE_CODEGEN)
    add_compile_definitions(FE_CODEGEN)
endif ()

# Shipping builds exclude editor, development tools, asset building and tests.
option(FE_SHIPPING "Build shipping executables without development tools" OFF)
if (FE_SHIPPING)
    add_compile_definitions(FE_SHIPPING=1)
    set(FE_BUILD_TESTS OFF)
else ()
    set(FE_BUILD_TESTS ON)
endif ()

add_compile_definitions(TRACY_DELAYED_INIT)
add_compile_definitions(TRACY_MANUAL_LIFETIME)

function(fe_configure_target TARGET)
    # Warnings are not fatal for codegen: that build only feeds libclang and clangd
    if(FE_CODEGEN)
        set(FE_WERROR_MSVC "")
        set(FE_WERROR_CLANG "")
    else()
        set(FE_WERROR_MSVC /WX)
        set(FE_WERROR_CLANG -Werror)
    endif()
    if(FE_COMPILER_MSVC)
        target_compile_options(${TARGET} PRIVATE
            /EHs-c- /D_HAS_EXCEPTIONS=0 /fp:fast
            /Zc:preprocessor /arch:AVX /utf-8
            /W4 ${FE_WERROR_MSVC} /wd4324 /wd4201 /wd4127 /wd4373
            $<$<CONFIG:Debug>:/d2Obforceinline>)
    else()
        target_compile_options(${TARGET} PRIVATE -fno-exceptions -Wall ${FE_WERROR_CLANG} -mavx -ffast-math
			-Wno-deprecated-builtins -Wno-language-extension-token)
    endif()

    if(NOT FE_CODEGEN)
        set_target_properties(${TARGET} PROPERTIES UNITY_BUILD ON)
    endif()
    set_target_properties(${TARGET} PROPERTIES UNITY_BUILD_BATCH_SIZE 16)

    get_target_property(TARGET_SOURCES ${TARGET} SOURCES)
    foreach(SOURCE IN LISTS TARGET_SOURCES)
        if(SOURCE MATCHES "(^|[/\\\\])Reflection\\.gen\\.cpp$")
            set_source_files_properties(${SOURCE} PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON)
        endif()
    endforeach()
endfunction()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})

set_property(GLOBAL PROPERTY USE_FOLDERS ON)
