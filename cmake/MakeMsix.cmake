# Build the Microsoft Store .msix. Run as a script by the package_msix target:
#
#   cmake -DSTAGE_DIR=<installed tree> -DMANIFEST_IN=<AppxManifest.xml.in>
#         -DASSETS_DIR=<scripts/msix/Assets> -DWORK_DIR=<scratch dir>
#         -DMSIX_VERSION=<a.b.c.0> -DOUTFILE=<result.msix>
#         [-DCOMPILER_ID=<GNU|MSVC|...>] -P MakeMsix.cmake
#
# The package is the staged install tree (the same files the NSIS installer
# ships: bin/, plugins/, translations/) plus the manifest, the logo images and
# a resources.pri index. Nothing is captured from a running installer, so the
# package holds only mdv.
#
# makeappx and makepri come with the Windows SDK. They are found under
# "Windows Kits\10\bin\<version>\x64", newest version first.
cmake_minimum_required(VERSION 3.21)

foreach(_var STAGE_DIR MANIFEST_IN ASSETS_DIR WORK_DIR MSIX_VERSION OUTFILE)
    if(NOT DEFINED ${_var})
        message(FATAL_ERROR "MakeMsix.cmake: ${_var} is not set")
    endif()
endforeach()

set(_kits "$ENV{ProgramFiles\(x86\)}/Windows Kits/10/bin")
file(TO_CMAKE_PATH "${_kits}" _kits)
file(GLOB _sdk_bins LIST_DIRECTORIES true "${_kits}/10.*")
list(SORT _sdk_bins COMPARE NATURAL ORDER DESCENDING)
set(_hints "")
foreach(_dir IN LISTS _sdk_bins)
    list(APPEND _hints "${_dir}/x64")
endforeach()
find_program(MAKEAPPX makeappx HINTS ${_hints})
find_program(MAKEPRI makepri HINTS ${_hints})
if(NOT MAKEAPPX OR NOT MAKEPRI)
    message(FATAL_ERROR
        "makeappx / makepri not found. Install the Windows SDK "
        "(winget install Microsoft.WindowsSDK.10.0.26100).")
endif()

# Lay the package out from scratch: stale files must not ride along.
set(_layout "${WORK_DIR}/layout")
file(REMOVE_RECURSE "${WORK_DIR}")
file(MAKE_DIRECTORY "${_layout}")
file(COPY "${STAGE_DIR}/" DESTINATION "${_layout}")
file(COPY "${ASSETS_DIR}/" DESTINATION "${_layout}/Assets")
configure_file("${MANIFEST_IN}" "${_layout}/AppxManifest.xml" @ONLY)

if(NOT EXISTS "${_layout}/bin/mdv.exe")
    message(FATAL_ERROR "no bin/mdv.exe in ${STAGE_DIR}. Was it installed?")
endif()

# A packaged app loads DLLs only from its own package (never PATH), so the
# staged tree has to be complete. The official Qt builds' deployment is; MSYS2's
# puts plugins elsewhere and leaves out the runtime DLLs. Still pack it — the
# manifest and logos can be checked — but say that it will not start.
#
# Every build needs the platform plugin. The MinGW runtime DLL is only looked
# for when the app was built with MinGW (COMPILER_ID, passed by the
# package_msix target): an MSVC build has no use for it.
set(_missing "")
if(NOT EXISTS "${_layout}/plugins/platforms/qwindows.dll")
    list(APPEND _missing "plugins/platforms/qwindows.dll")
endif()
if("${COMPILER_ID}" STREQUAL "GNU"
   AND NOT EXISTS "${_layout}/bin/libstdc++-6.dll")
    list(APPEND _missing "bin/libstdc++-6.dll")
endif()
if(_missing)
    list(JOIN _missing ", " _missing)
    message(WARNING
        "The staged files are not self-contained (missing: ${_missing}), "
        "which is typical of MSYS2's Qt. This package will NOT start once "
        "installed. "
        "Build it with an official Qt build (the release workflow does), or "
        "see DEVELOPMENT.md.")
endif()

# resources.pri maps the names the manifest uses (Assets\StoreLogo.png) to the
# scale- and size-qualified files actually shipped.
function(_run)
    execute_process(COMMAND ${ARGN}
        WORKING_DIRECTORY "${_layout}"
        RESULT_VARIABLE _rc OUTPUT_VARIABLE _out ERROR_VARIABLE _out)
    if(NOT _rc EQUAL 0)
        message(FATAL_ERROR "failed (${_rc}): ${ARGN}\n${_out}")
    endif()
endfunction()

_run("${MAKEPRI}" createconfig /cf "${WORK_DIR}/priconfig.xml" /dq en-US /o)
# By default makepri splits the index into one resources.scale-NNN.pri per
# display scale, which is for app bundles with separate resource packages.
# This is a single package, so drop that section and keep one resources.pri.
file(READ "${WORK_DIR}/priconfig.xml" _priconfig)
string(REGEX REPLACE "<packaging>.*</packaging>" "" _priconfig "${_priconfig}")
file(WRITE "${WORK_DIR}/priconfig.xml" "${_priconfig}")
_run("${MAKEPRI}" new /pr "${_layout}" /cf "${WORK_DIR}/priconfig.xml"
     /mn "${_layout}/AppxManifest.xml" /of "${_layout}/resources.pri" /o)

get_filename_component(_outdir "${OUTFILE}" DIRECTORY)
file(MAKE_DIRECTORY "${_outdir}")
_run("${MAKEAPPX}" pack /o /d "${_layout}" /p "${OUTFILE}")
message(STATUS "MSIX: ${OUTFILE}")
