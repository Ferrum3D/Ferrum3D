# A game project is a gameplay library, an optional editor library and the project's ferrum executable, which runs the game
# by default and adds the editor and the asset commands outside shipping builds.
function(fe_add_game_project NAME)
    cmake_parse_arguments(GAME "" "LIBRARY_DIRECTORY;EDITOR_DIRECTORY;MAIN;ASSET_DIRECTORY;SHADER_DIRECTORY;FOLDER"
        "LINK_LIBRARIES;EDITOR_LINK_LIBRARIES" ${ARGN})
    foreach(REQUIRED LIBRARY_DIRECTORY MAIN ASSET_DIRECTORY)
        if(NOT GAME_${REQUIRED})
            message(FATAL_ERROR "fe_add_game_project(${NAME}): ${REQUIRED} is required")
        endif()
    endforeach()

    get_filename_component(MAIN_NAME "${GAME_MAIN}" NAME)
    if(NOT MAIN_NAME STREQUAL "main.cpp")
        message(FATAL_ERROR "fe_add_game_project(${NAME}): the entry point source must be named main.cpp")
    endif()

    # Gameplay code, shared by the game and the editor; it must build without the editor.
    get_filename_component(LIBRARY_DIRECTORY "${GAME_LIBRARY_DIRECTORY}" ABSOLUTE)
    get_filename_component(ASSET_DIRECTORY "${GAME_ASSET_DIRECTORY}" ABSOLUTE)
    file(GLOB_RECURSE LIBRARY_SOURCES CONFIGURE_DEPENDS "${LIBRARY_DIRECTORY}/*.cpp" "${LIBRARY_DIRECTORY}/*.h")
    add_library(${NAME}_Lib STATIC ${LIBRARY_SOURCES})
    fe_configure_target(${NAME}_Lib)
    target_include_directories(${NAME}_Lib PUBLIC "${LIBRARY_DIRECTORY}/Public")
    target_include_directories(${NAME}_Lib PRIVATE "${LIBRARY_DIRECTORY}/Private")
    target_link_libraries(${NAME}_Lib PUBLIC FeGameFramework FeCli ${GAME_LINK_LIBRARIES})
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

    # UI fonts shared by the game's debug UI and the editor; FeFramework falls back to ThirdParty when they are missing.
    foreach(FONT_FILE
            "nerd-fonts/SymbolsNerdFontMono-Regular.ttf"
            "inter/Inter-Regular.ttf"
            "inter/Inter-SemiBold.ttf"
            "jetbrains-mono/JetBrainsMono-Regular.ttf")
        get_filename_component(FONT_NAME "${FONT_FILE}" NAME)
        configure_file("${FE_PROJECT_ROOT}/ThirdParty/${FONT_FILE}" "${CMAKE_CURRENT_BINARY_DIR}/Editor/Fonts/${FONT_NAME}" COPYONLY)
    endforeach()

    configure_file("${FE_PROJECT_ROOT}/ThirdParty/nerd-fonts/LICENSE"
        "${CMAKE_CURRENT_BINARY_DIR}/Editor/Fonts/LICENSE" COPYONLY)
    configure_file("${FE_PROJECT_ROOT}/ThirdParty/inter/LICENSE"
        "${CMAKE_CURRENT_BINARY_DIR}/Editor/Fonts/LICENSE-Inter" COPYONLY)
    configure_file("${FE_PROJECT_ROOT}/ThirdParty/jetbrains-mono/LICENSE"
        "${CMAKE_CURRENT_BINARY_DIR}/Editor/Fonts/LICENSE-JetBrainsMono" COPYONLY)

    set(TARGETS ${NAME}_Lib ${NAME})
    add_executable(${NAME} "${GAME_MAIN}")
    fe_configure_target(${NAME})
    target_link_libraries(${NAME} PRIVATE ${NAME}_Lib)

    # Editor code of the project, which only development builds have.
    if(NOT FE_SHIPPING)
        if(GAME_EDITOR_DIRECTORY)
            get_filename_component(EDITOR_DIRECTORY "${GAME_EDITOR_DIRECTORY}" ABSOLUTE)
            file(GLOB_RECURSE EDITOR_SOURCES CONFIGURE_DEPENDS "${EDITOR_DIRECTORY}/*.cpp" "${EDITOR_DIRECTORY}/*.h")
            add_library(${NAME}_Editor STATIC ${EDITOR_SOURCES})
            fe_configure_target(${NAME}_Editor)
            target_include_directories(${NAME}_Editor PUBLIC "${EDITOR_DIRECTORY}/Public")
            target_include_directories(${NAME}_Editor PRIVATE "${EDITOR_DIRECTORY}/Private")
            target_link_libraries(${NAME}_Editor PUBLIC ${NAME}_Lib FeEditor ${GAME_EDITOR_LINK_LIBRARIES})
            target_link_libraries(${NAME} PRIVATE ${NAME}_Editor)
            list(APPEND TARGETS ${NAME}_Editor)
        endif()

        target_link_libraries(${NAME} PRIVATE FeCliTools)
    endif()

    # Every project has a ferrum executable, so each goes to a directory of its own with the libraries it links. Like the
    # other executables, it loads the shader compiler found on the path.
    set_target_properties(${NAME} PROPERTIES
        OUTPUT_NAME "ferrum"
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/${NAME}")
    if(TARGET TracyClient)
        get_target_property(TRACY_TYPE TracyClient TYPE)
        if(TRACY_TYPE STREQUAL "SHARED_LIBRARY")
            add_custom_command(TARGET ${NAME} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:TracyClient> $<TARGET_FILE_DIR:${NAME}>)
        endif()
    endif()

    if(GAME_FOLDER)
        set_target_properties(${TARGETS} PROPERTIES FOLDER "${GAME_FOLDER}")
    endif()
endfunction()
