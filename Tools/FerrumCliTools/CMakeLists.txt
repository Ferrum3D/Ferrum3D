file(GLOB_RECURSE PUBLIC_HEADERS CONFIGURE_DEPENDS "Public/*.h")
file(GLOB_RECURSE PRIVATE_SOURCES CONFIGURE_DEPENDS "Private/*.cpp" "Private/*.h")
file(GLOB GENERATED_SOURCES CONFIGURE_DEPENDS "*.gen.cpp")

# The development commands of every ferrum executable; projects link it outside shipping builds.
add_library(FeCliTools STATIC ${PUBLIC_HEADERS} ${PRIVATE_SOURCES} ${GENERATED_SOURCES})
fe_configure_target(FeCliTools)
target_include_directories(FeCliTools PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/Public")
target_include_directories(FeCliTools PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/Private")
target_link_libraries(FeCliTools PUBLIC FeCli PRIVATE AssetBuilder FeEditor)
set_target_properties(FeCliTools PROPERTIES FOLDER "Tools")
get_property(TARGET_SOURCE_FILES TARGET FeCliTools PROPERTY SOURCES)
source_group(TREE "${CMAKE_CURRENT_LIST_DIR}" FILES ${TARGET_SOURCE_FILES})

# The engine's ferrum, without a project.
add_executable(FerrumCli Standalone/main.cpp)
fe_configure_target(FerrumCli)
target_link_libraries(FerrumCli PRIVATE FeCliTools)
set_target_properties(FerrumCli PROPERTIES
    FOLDER "Tools"
    OUTPUT_NAME "ferrum"
)
