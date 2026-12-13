# A game project is a gameplay library, an optional editor library and the project's ferrum executable, which runs the game
# by default and adds the editor and the asset commands outside shipping builds. PROJECT_FILE is the project's project.json:
# development executables load it from --project, which the debugger passes, and shipping executables embed it, so they run
# from the executable and the built artifacts alone.
function(fe_add_game_project NAME)
    cmake_parse_arguments(GAME "" "LIBRARY_DIRECTORY;EDITOR_DIRECTORY;MAIN;PROJECT_FILE;SHADER_DIRECTORY;FOLDER"
        "LINK_LIBRARIES;EDITOR_LINK_LIBRARIES" ${ARGN})
    foreach(REQUIRED LIBRARY_DIRECTORY MAIN PROJECT_FILE)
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
    get_filename_component(PROJECT_FILE "${GAME_PROJECT_FILE}" ABSOLUTE)
    file(GLOB_RECURSE LIBRARY_SOURCES CONFIGURE_DEPENDS "${LIBRARY_DIRECTORY}/*.cpp" "${LIBRARY_DIRECTORY}/*.h")
    add_library(${NAME}_Lib STATIC ${LIBRARY_SOURCES})
    fe_configure_target(${NAME}_Lib)
    target_include_directories(${NAME}_Lib PUBLIC "${LIBRARY_DIRECTORY}/Public")
    target_include_directories(${NAME}_Lib PRIVATE "${LIBRARY_DIRECTORY}/Private")
    target_link_libraries(${NAME}_Lib PUBLIC FeGameFramework FeCli ${GAME_LINK_LIBRARIES})

    # A game with shaders passes SHADER_DIRECTORY for the headers that its C++ code shares with them. Development builds read
    # the sources from m_shaderDirectory in project.json; shipping builds read the game's shader package in the catalog.
    if(GAME_SHADER_DIRECTORY)
        get_filename_component(SHADER_DIRECTORY "${GAME_SHADER_DIRECTORY}" ABSOLUTE)
        target_include_directories(${NAME}_Lib PUBLIC "${SHADER_DIRECTORY}")
    endif()

    set(TARGETS ${NAME}_Lib ${NAME})
    add_executable(${NAME} "${GAME_MAIN}")
    fe_configure_target(${NAME})
    target_link_libraries(${NAME} PRIVATE ${NAME}_Lib)

    if(FE_SHIPPING)
        # Editing the project file configures again, which embeds the new contents.
        file(READ "${PROJECT_FILE}" PROJECT_FILE_HEX HEX)
        string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," PROJECT_FILE_BYTES "${PROJECT_FILE_HEX}")
        set(PROJECT_FILE_SOURCE "${CMAKE_CURRENT_BINARY_DIR}/${NAME}ProjectFile.cpp")
        configure_file("${FE_PROJECT_ROOT}/cmake/ProjectFile.cpp.in" "${PROJECT_FILE_SOURCE}" @ONLY)
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${PROJECT_FILE}")
        target_sources(${NAME} PRIVATE "${PROJECT_FILE_SOURCE}")
        set_source_files_properties("${PROJECT_FILE_SOURCE}" PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON)
    endif()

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
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/${NAME}"
        VS_DEBUGGER_COMMAND_ARGUMENTS "--project \"${PROJECT_FILE}\"")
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
