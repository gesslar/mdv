# Switch CMake's deprecation diagnostics off for ONE third-party subproject.
#
# Not include()d directly. Point CMAKE_PROJECT_<name>_INCLUDE at this file
# and CMake runs it inside that project's own scope, right after its project()
# call — so the setting covers that dependency's CMake files and nothing else.
# A deprecation in mdv's own CMake still warns.
#
# Why it has to be done this way: the diagnostic state is captured when the
# FetchContent module is loaded, so a cmake_diagnostic(SET ...) wrapped around
# FetchContent_MakeAvailable() never reaches the dependency.
#
# cmake_diagnostic() exists from CMake 4.4; older versions don't emit the
# warnings this is for, so there is nothing to do there.
if(CMAKE_VERSION VERSION_GREATER_EQUAL 4.4)
    cmake_diagnostic(SET CMD_DEPRECATED IGNORE)
endif()
