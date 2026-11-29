add_subdirectory(Framework)
add_subdirectory(Graphics)
add_subdirectory(GameFramework)
add_subdirectory(FerrumCli)
if(NOT FE_SHIPPING)
    add_subdirectory(DevTools)
    add_subdirectory(Editor)
endif()

