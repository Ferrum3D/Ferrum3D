set(TRACY_FIBERS ON CACHE BOOL "" FORCE)
set(TRACY_ON_DEMAND ON CACHE BOOL "" FORCE)
set(TRACY_STATIC OFF CACHE BOOL "" FORCE)
add_subdirectory(${FE_THIRD_PARTY_DIR}/tracy)


set_target_properties(TracyClient PROPERTIES FOLDER "ThirdParty")

if(WIN32)
    target_sources(TracyClient PRIVATE ${CMAKE_CURRENT_LIST_DIR}/tracy/DbgHelpLock.cpp)
    target_compile_definitions(TracyClient PRIVATE TRACY_DBGHELP_LOCK=FeDbgHelp)
endif()
