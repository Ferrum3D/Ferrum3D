file(GLOB_RECURSE SOURCES
    CONFIGURE_DEPENDS
    LIST_DIRECTORIES false
    RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}"
    "*.cpp"
    "*.h"
)

add_executable(RendererSample ${SOURCES})

fe_configure_target(RendererSample)

# The sample is debugged with its project file; a distributed executable finds project.json next to itself.
set_target_properties(RendererSample PROPERTIES
    FOLDER "Samples"
    VS_DEBUGGER_COMMAND_ARGUMENTS "--project \"${CMAKE_CURRENT_SOURCE_DIR}/project.json\"")
target_link_libraries(RendererSample FeCore FeFramework FeGraphics)
