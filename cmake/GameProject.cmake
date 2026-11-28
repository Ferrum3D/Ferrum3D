# All game and game-specific editor code belongs in the shared library directory.
function(fe_add_game_project NAME)
    cmake_parse_arguments(GAME "" "LIBRARY_DIRECTORY;GAME_MAIN;EDITOR_MAIN;ASSET_DIRECTORY;SHADER_DIRECTORY;FOLDER" "LINK_LIBRARIES" ${ARGN})
    foreach(REQUIRED LIBRARY_DIRECTORY GAME_MAIN EDITOR_MAIN ASSET_DIRECTORY)
        if(NOT GAME_${REQUIRED})
            message(FATAL_ERROR "fe_add_game_project(${NAME}): ${REQUIRED} is required")
        endif()
    endforeach()
    foreach(MAIN ${GAME_GAME_MAIN} ${GAME_EDITOR_MAIN})
        get_filename_component(MAIN_NAME "${MAIN}" NAME)
        if(NOT MAIN_NAME STREQUAL "main.cpp")
            message(FATAL_ERROR "fe_add_game_project(${NAME}): launcher source must be named main.cpp")
        endif()
    endforeach()

    get_filename_component(LIBRARY_DIRECTORY "${GAME_LIBRARY_DIRECTORY}" ABSOLUTE)
    get_filename_component(ASSET_DIRECTORY "${GAME_ASSET_DIRECTORY}" ABSOLUTE)
    file(GLOB_RECURSE LIBRARY_SOURCES CONFIGURE_DEPENDS "${LIBRARY_DIRECTORY}/*.cpp" "${LIBRARY_DIRECTORY}/*.h")
    add_library(${NAME}_Lib STATIC ${LIBRARY_SOURCES})
    fe_configure_target(${NAME}_Lib)
    target_include_directories(${NAME}_Lib PUBLIC "${LIBRARY_DIRECTORY}/Public")
    target_include_directories(${NAME}_Lib PRIVATE "${LIBRARY_DIRECTORY}/Private")
    target_link_libraries(${NAME}_Lib PUBLIC FeGameFramework ${GAME_LINK_LIBRARIES})
    if(NOT FE_SHIPPING)
        target_link_libraries(${NAME}_Lib PUBLIC FeEditor)
    endif()
    target_compile_definitions(${NAME}_Lib PRIVATE
        FE_GAME_ASSET_DIRECTORY="${ASSET_DIRECTORY}"
        FE_GAME_RUNTIME_DIRECTORY="${CMAKE_CURRENT_BINARY_DIR}")

    # Engine modules register their own shader directories. A game with shaders passes SHADER_DIRECTORY and registers
    # FE_GAME_SHADER_DIRECTORY with Graphics::Core::AddShaderSourceDirectory during startup.
    if(GAME_SHADER_DIRECTORY)
        get_filename_component(SHADER_DIRECTORY "${GAME_SHADER_DIRECTORY}" ABSOLUTE)
        target_include_directories(${NAME}_Lib PUBLIC "${SHADER_DIRECTORY}")
        target_compile_definitions(${NAME}_Lib PRIVATE FE_GAME_SHADER_DIRECTORY="${SHADER_DIRECTORY}")
    endif()

    configure_file("${FE_PROJECT_ROOT}/ThirdParty/nerd-fonts/SymbolsNerdFontMono-Regular.ttf"
        "${CMAKE_CURRENT_BINARY_DIR}/Editor/Fonts/SymbolsNerdFontMono-Regular.ttf" COPYONLY)
    configure_file("${FE_PROJECT_ROOT}/ThirdParty/nerd-fonts/LICENSE"
        "${CMAKE_CURRENT_BINARY_DIR}/Editor/Fonts/LICENSE" COPYONLY)

    set(LAUNCHERS ${NAME})
    add_executable(${NAME} "${GAME_GAME_MAIN}")
    if(NOT FE_SHIPPING)
        add_executable(${NAME}_Editor "${GAME_EDITOR_MAIN}")
        list(APPEND LAUNCHERS ${NAME}_Editor)
    endif()

    foreach(TARGET ${LAUNCHERS})
        fe_configure_target(${TARGET})
        target_link_libraries(${TARGET} PRIVATE ${NAME}_Lib)
    endforeach()

    if(GAME_FOLDER)
        set_target_properties(${NAME}_Lib ${LAUNCHERS} PROPERTIES FOLDER "${GAME_FOLDER}")
    endif()
endfunction()
