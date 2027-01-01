cmake_minimum_required(VERSION 3.21)

# macOS: the oldest release the app bundle runs on. Without it the binary
# targets the build machine's own macOS and refuses to start on anything
# older. 13 (Ventura) is the oldest Qt 6.10 supports. Must be set before
# project(); ignored on other systems.
set(CMAKE_OSX_DEPLOYMENT_TARGET "13.0" CACHE STRING
    "Oldest macOS the app runs on")

project(mdv
    VERSION 2.14.2
    DESCRIPTION "An offline Markdown viewer for everybody! For free! Huzzah!"
    LANGUAGES C CXX
)

# Compile through ccache when it is installed. Ninja only skips work inside one
# build directory; ccache also reuses results across build/ and build-release/,
# after `make clean` or `make distclean`, across branch switches, and for the
# fetched dependencies (KSyntaxHighlighting, md4c), which are
# rebuilt from scratch whenever their build directory is. Set before any
# FetchContent call so those targets pick it up too. Off with
# -DMDV_USE_CCACHE=OFF; a launcher passed on the command line (or by a
# toolchain file) for either language wins for that language.
option(MDV_USE_CCACHE "Compile through ccache when it is installed" ON)
if(MDV_USE_CCACHE)
    find_program(CCACHE_PROGRAM ccache)
    if(CCACHE_PROGRAM)
        foreach(_lang C CXX)
            if(NOT CMAKE_${_lang}_COMPILER_LAUNCHER)
                set(CMAKE_${_lang}_COMPILER_LAUNCHER "${CCACHE_PROGRAM};namespace=mdv")
                message(STATUS "Compiling ${_lang} through ccache: ${CCACHE_PROGRAM}")
            endif()
        endforeach()
    endif()
endif()

# Watch every use of memory, and stop at the first wrong one: used after being
# freed, read past its end, never freed, or anything else C++ leaves undefined.
# For `make memcheck`. Set before any FetchContent call so those are watched too.
option(MDV_SANITIZE "Build with AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
if(MDV_SANITIZE)
    add_compile_options(-fsanitize=address,undefined
        -fno-sanitize-recover=all -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
endif()

# Single source of the app's identity. project() above owns the version and the
# name (PROJECT_VERSION / PROJECT_NAME); MDV_ORG is the one extra string. These
# feed the binary (compile defs), CPack (cmake/Packaging.cmake), and the
# AppStream metainfo (configure_file) — so cutting a release is a one-line bump
# of VERSION above, nowhere else.
set(MDV_ORG "gesslar")
# AppStream release date = the commit date of the built ref. Stable for a given
# source state (rebuilding never moves it) and, for a CD release built from a
# tag, it IS the tag date. Falls back to the build date only when git is
# unavailable (e.g. a source tarball with no .git).
find_package(Git QUIET)
if(Git_FOUND)
    execute_process(
        COMMAND ${GIT_EXECUTABLE} log -1 --format=%cd --date=short
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
        OUTPUT_VARIABLE MDV_RELEASE_DATE
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET)
endif()
if(NOT MDV_RELEASE_DATE)
    string(TIMESTAMP MDV_RELEASE_DATE "%Y-%m-%d" UTC)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Note: AUTOMOC/AUTOUIC/AUTORCC are enabled per-target on `mdv` (below), not
# globally, so they don't leak into the FetchContent'd md4c build.

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

# Qt6Gui's exported config does find_dependency(WrapVulkanHeaders), which prints
# a "Could NOT find WrapVulkanHeaders" warning on boxes without the Vulkan SDK
# even though Qt builds & runs fine without it (it's an optional Vulkan-QPA
# integration). We never touch Qt's Vulkan path, so skip the find_package
# probe — the warning goes away and Qt links exactly the same.
set(CMAKE_DISABLE_FIND_PACKAGE_WrapVulkanHeaders ON)
find_package(Qt6 6.10 REQUIRED COMPONENTS Widgets)

# --- Non-Qt dependencies ------------------------------------------------------
#
# Acquisition rule for build-time deps: take them from the system package
# manager wherever it has them (Linux), and only build in-tree where the
# platform has no package, or where we need a fix no release has yet (md4c,
# below). Distribution linkage — which .so the
# .deb pulls, which .dll the installer bundles — is a packaging concern handled
# downstream, NOT here. DEVELOPMENT.md has the per-platform install steps.

# md4c (CommonMark + GFM markdown parser). We use the C library directly
# rather than QTextDocument::setMarkdown because the latter bakes explicit
# character formats into the document that override CSS supplied via
# setDefaultStyleSheet.
#
# md4c is the one dependency we build into mdv on EVERY platform instead of
# taking the system package. Releases up to 0.6.0 turn a tab at the start of a
# code line into four spaces, so a Makefile recipe copied out of mdv doesn't
# run; that is fixed upstream (mity/md4c#448) but not yet in a release, and
# distros ship anything from 0.5.1 to 0.5.3. Pinning the fixed commit gives
# every package the same parser. Once a release with the fix has reached the
# distros we target, this can go back to find_package(md4c).
#
# It is three C files, so we compile them into our own static library rather
# than add_subdirectory() its project: no install rules to keep out of the
# packages, no md2html tool, no flags of theirs to inherit. SOURCE_SUBDIR
# names a directory that doesn't exist, which is the documented way to have
# FetchContent download a project without adding it to the build.
#
# Offline builds (the Flatpak sandbox) pass -DFETCHCONTENT_SOURCE_DIR_MD4C=...
# pointing at a checkout of the same commit; see dev.gesslar.mdv.yml.
include(FetchContent)
FetchContent_Declare(
    md4c
    GIT_REPOSITORY https://github.com/mity/md4c.git
    # master as of 2026-10-19; contains "Preserve tabs in verbatim block
    # indentation" (2671f25). A commit id can't be fetched shallow.
    GIT_TAG f9e5eb232b95b737373ae706648cb75bd259ed1a
    SOURCE_SUBDIR not-built-as-a-subproject
)
FetchContent_MakeAvailable(md4c)
add_library(mdv_md4c STATIC
    ${md4c_SOURCE_DIR}/src/md4c.c
    ${md4c_SOURCE_DIR}/src/md4c-html.c
    ${md4c_SOURCE_DIR}/src/entity.c)
target_include_directories(mdv_md4c SYSTEM PUBLIC ${md4c_SOURCE_DIR}/src)
target_compile_definitions(mdv_md4c PRIVATE MD4C_USE_UTF8)
# Third-party code: its warnings aren't ours to act on.
target_compile_options(mdv_md4c PRIVATE
    $<$<C_COMPILER_ID:GNU,Clang,AppleClang>:-w>
    $<$<C_COMPILER_ID:MSVC>:/w>)
set(MD4C mdv_md4c)

# rapidyaml reads front matter. It is vendored in its single-header form under
# third_party/rapidyaml, pinned to the commit named in the README there, so
# every package (the offline Flatpak build too) gets the same parser with
# nothing to download. ryml.cpp compiles its implementation once.
add_library(mdv_ryml STATIC third_party/rapidyaml/ryml.cpp)
target_include_directories(mdv_ryml SYSTEM PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/rapidyaml)
# A tab after a key's colon or a list's dash is read as the space it stands
# for ("title:<tab>Hello"), which rapidyaml only does when asked. On everything
# that includes the header, since it changes the parser inside it.
target_compile_definitions(mdv_ryml PUBLIC RYML_WITH_TAB_TOKENS)
# Its code for writing a decimal number as text uses std::to_chars, which
# macOS has from 13.3 and mdv runs from 13.0: there it doesn't compile. With
# this it uses snprintf. Set everywhere, so every system runs the same code;
# mdv never asks it to write a number.
target_compile_definitions(mdv_ryml PUBLIC MDV_RYML_NO_STD_TOCHARS)
# Third-party code: its warnings aren't ours to act on.
target_compile_options(mdv_ryml PRIVATE
    $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-w>
    $<$<CXX_COMPILER_ID:MSVC>:/w>)

if(WIN32)
    # FetchContent'd subprojects (KSH, ECM) all call install() at
    # configure time. Those rules bake into cmake_install.cmake and CPack
    # would otherwise ship KSH headers and .cmake configs, etc. as part of
    # the mdv installer. The clean way to silence them is to override the
    # built-in install() command with a gated forwarder: by default it's a
    # no-op, and we flip the gate ON only for our own install rules below.
    #
    # Redefining install() makes the original built-in reachable as _install
    # (CMake renames the prior definition under that underscore name). One
    # level of shadowing is reliable; doing it more than once gets ambiguous,
    # which is why we use a single override + a flag rather than re-overriding.
    set(_mdv_install_enabled OFF)
    function(install)
        if(_mdv_install_enabled)
            _install(${ARGV})
        endif()
    endfunction()
endif()

# KSyntaxHighlighting — code-block tokenizer; we map its default styles onto
# the active content theme's syntax.* colors.
#
# System package on Linux, FetchContent on
# Windows where there's no package. KSH is a KDE Framework, so the Windows
# branch also has to FetchContent extra-cmake-modules (ECM) first — KSH does
# find_package(ECM) at configure time. The KSH build also runs the
# katehighlightingindexer host tool and lrelease, which is why this is a
# *native* Windows path only — cross-compiling KSH from Linux trips on those
# host tools (they get built for the Windows target and can't run on the Linux
# host that's doing the build).
#
# The imported target names differ between paths:
# find_package gives `KF6::SyntaxHighlighting`; the in-build FetchContent gives
# the same namespaced alias (KDE Frameworks add it via add_library(ALIAS)).
# The ${KSH} indirection keeps the link line uniform regardless. macOS takes
# the same in-tree route as Windows: neither has a KF6 package to find, and
# the static library leaves nothing extra to deploy into the app bundle.
if(WIN32 OR APPLE)
    # KSH pulls Qt6::Network transitively. On Linux the system
    # find_package(KF6SyntaxHighlighting) drags it in via the exported config's
    # find_dependency(); on the FetchContent path the consumer (this project)
    # has to declare it. Add it once here so the warning goes away and the
    # link line is honest.
    find_package(Qt6 6.10 REQUIRED COMPONENTS Network)

    include(FetchContent)
    set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
    # XercesC is an optional KSH dep used for richer XML validation; we don't
    # need it, and skipping the find_package avoids a "not found" warning on
    # boxes without it. Translations + the katehighlightingindexer build and
    # run natively here, so they don't need disabling.
    set(CMAKE_DISABLE_FIND_PACKAGE_XercesC ON CACHE BOOL "" FORCE)

    # Trim KSH down to just the library + indexer (the parts we link against /
    # need at build time). Three knobs:
    #   1. Qt6Quick disabled → no kquicksyntaxhighlightingplugin (a QML plugin
    #      we never load). This also silences three -Wmissing-include-dirs
    #      warnings the plugin's autogen emits during compile.
    #   2. DISABLE_ALL_OPTIONAL_SUBDIRECTORIES → KSH's examples/ subtrees
    #      (codeeditor, codepdfprinter, minimaltest) default OFF via ECM's
    #      ecm_optional_add_subdirectory. Speeds up clean builds; removes noise.
    #   3. KDE_INSTALL_* preseeded from Qt's GNUInstallDirs values to head off
    #      KDEInstallDirs' four "got its value from CMAKE_INSTALL_*DIR" warnings
    #      (Qt's find_package(Qt6) includes GNUInstallDirs first, then KSH's
    #      include(KDEInstallDirs) flags the cross-include). The defines exist
    #      because of that order, so just adopt them explicitly.
    # The ksyntaxhighlighter6 CLI executable still builds (no upstream off-
    # switch and it's warning-free), but it's not linked into mdv.exe and its
    # install() rules are suppressed.
    set(CMAKE_DISABLE_FIND_PACKAGE_Qt6Quick ON CACHE BOOL "" FORCE)
    set(DISABLE_ALL_OPTIONAL_SUBDIRECTORIES ON CACHE BOOL "" FORCE)
    # ECM's KDEFrameworkCompilerSettings probes for Sphinx (KSH doc builder).
    # We're not building KSH's docs, so skip the probe — silences the
    # "Could NOT find Sphinx" line on every configure.
    set(CMAKE_DISABLE_FIND_PACKAGE_Sphinx ON CACHE BOOL "" FORCE)
    include(GNUInstallDirs)
    foreach(_dir BINDIR SBINDIR LIBEXECDIR SYSCONFDIR SHAREDSTATEDIR
                 LOCALSTATEDIR RUNSTATEDIR LIBDIR INCLUDEDIR OLDINCLUDEDIR
                 DATAROOTDIR DATADIR INFODIR LOCALEDIR MANDIR DOCDIR)
        if(NOT DEFINED KDE_INSTALL_${_dir} AND DEFINED CMAKE_INSTALL_${_dir})
            set(KDE_INSTALL_${_dir} "${CMAKE_INSTALL_${_dir}}" CACHE PATH "")
        endif()
    endforeach()

    # --- extra-cmake-modules ----------------------------------------------
    #
    # KSH's CMakeLists does find_package(ECM NO_MODULE REQUIRED) plus a
    # batch of include(ECM*). FetchContent_MakeAvailable() on ECM by itself
    # is not enough: ECM's build-tree ECMConfig.cmake sets its module path
    # to the eventual install location (which doesn't exist), so the
    # subsequent include() calls in KSH fail to find ECMGenerateHeaders etc.
    #
    # ECM is a pure-CMake "no compile" project — installing it is just a
    # file copy. So we clone, configure, and install it to a local prefix
    # inside the build dir, then add that prefix to CMAKE_PREFIX_PATH. From
    # KSH's point of view ECM looks system-installed and everything resolves.
    #
    # We cache the install (gate on ECMConfig.cmake's existence) so reconfigures
    # don't re-clone.
    set(ECM_LOCAL_PREFIX "${CMAKE_BINARY_DIR}/_ecm-prefix")
    if(NOT EXISTS "${ECM_LOCAL_PREFIX}/share/ECM/cmake/ECMConfig.cmake")
        set(_ecm_src "${CMAKE_BINARY_DIR}/_ecm-src")
        set(_ecm_bld "${CMAKE_BINARY_DIR}/_ecm-build")
        if(NOT EXISTS "${_ecm_src}/CMakeLists.txt")
            find_package(Git REQUIRED)
            file(REMOVE_RECURSE "${_ecm_src}")
            # OUTPUT/ERROR_VARIABLE swallow git's progress chatter (the
            # "Cloning into ..." + detached-HEAD note + the harmless
            # "refs/tags/v6.26.0 <sha> is not a commit!" warning that git
            # emits on a shallow clone of an annotated-tag ref). On a real
            # failure we surface the captured output via FATAL_ERROR.
            execute_process(
                COMMAND "${GIT_EXECUTABLE}" clone --depth 1 --no-tags
                    --branch v6.26.0
                    https://invent.kde.org/frameworks/extra-cmake-modules.git
                    "${_ecm_src}"
                OUTPUT_VARIABLE _ecm_clone_log
                ERROR_VARIABLE _ecm_clone_log
                RESULT_VARIABLE _ecm_clone)
            if(NOT _ecm_clone EQUAL 0)
                message(FATAL_ERROR
                    "ECM clone failed (exit ${_ecm_clone}):\n${_ecm_clone_log}")
            endif()
        endif()
        execute_process(
            COMMAND "${CMAKE_COMMAND}"
                -S "${_ecm_src}" -B "${_ecm_bld}"
                -G "${CMAKE_GENERATOR}"
                "-DCMAKE_INSTALL_PREFIX=${ECM_LOCAL_PREFIX}"
                -DBUILD_TESTING=OFF
                # ECM is a "no compile" pure-CMake project, so it has no need
                # to probe for Sphinx (or anything else doc-related); skip the
                # find_package(Sphinx) inside its own configure to stop the
                # "Could NOT find Sphinx" line from bleeding into our log.
                -DCMAKE_DISABLE_FIND_PACKAGE_Sphinx=ON
            RESULT_VARIABLE _ecm_cfg)
        if(NOT _ecm_cfg EQUAL 0)
            message(FATAL_ERROR "ECM configure failed (exit ${_ecm_cfg})")
        endif()
        execute_process(
            COMMAND "${CMAKE_COMMAND}" --install "${_ecm_bld}"
            RESULT_VARIABLE _ecm_install)
        if(NOT _ecm_install EQUAL 0)
            message(FATAL_ERROR "ECM install failed (exit ${_ecm_install})")
        endif()
    endif()
    list(PREPEND CMAKE_PREFIX_PATH "${ECM_LOCAL_PREFIX}")

    # --- Perl (KSH build-time dep) ----------------------------------------
    #
    # KSH runs a Perl script during configure (the regex tester). Windows
    # doesn't ship Perl, but Git for Windows bundles one at
    # <git-prefix>/usr/bin/perl.exe, which the user already has installed if
    # they got here. Probe for it and seed PERL_EXECUTABLE if not on PATH,
    # so KSH's find_package(Perl) succeeds without the user having to install
    # Strawberry Perl separately. The CI side can `choco install strawberryperl`
    # if it'd rather have a dedicated one — this stays a fallback.
    find_program(PERL_EXECUTABLE perl)
    if(NOT PERL_EXECUTABLE)
        find_package(Git QUIET)
        if(GIT_EXECUTABLE)
            get_filename_component(_git_bin "${GIT_EXECUTABLE}" DIRECTORY)
            get_filename_component(_git_prefix "${_git_bin}" DIRECTORY)
            find_program(PERL_EXECUTABLE perl
                HINTS "${_git_prefix}/usr/bin"
                NO_DEFAULT_PATH)
        endif()
    endif()
    if(NOT PERL_EXECUTABLE)
        message(FATAL_ERROR
            "Perl is required to build KSyntaxHighlighting on Windows. "
            "Install Strawberry Perl (choco install strawberryperl) or "
            "Git for Windows (which bundles a Perl), and reconfigure.")
    endif()

    # --- KSyntaxHighlighting ----------------------------------------------
    #
    # Pinned to v6.26.0 so the API matches the Linux find_package side
    # (system KF6 is 6.26.0 on the dev box). With ECM resolvable from the
    # prefix above, KSH builds + installs its data resources into the lib,
    # so the deployed DLL travels with all syntax/theme defs baked in.
    FetchContent_Declare(
        KSyntaxHighlighting
        GIT_REPOSITORY https://invent.kde.org/frameworks/syntax-highlighting.git
        GIT_TAG v6.26.0
        GIT_SHALLOW TRUE
        # KSH carries translations of its own text into 87 languages, in
        # poqm/, and converts every one on each clean build (two steps apiece,
        # each printing a line about plural forms). Nothing ships the results:
        # KSH looks for them as files on disk, its install rules are off on
        # Windows, and macOS takes the app bundle from the build tree. Its
        # ecm_install_po_files_as_qm(poqm) does nothing when the folder is
        # missing, and there is no option to skip it, so the folder is removed
        # once the source has been fetched.
        PATCH_COMMAND ${CMAKE_COMMAND} -E rm -rf poqm
    )
    # On Windows install() is still gated OFF here (see the if(WIN32) block
    # above), so KSH's install rules become no-ops. macOS ships the app
    # bundle from the build tree and never runs them.
    # KSH 6.26's data/CMakeLists.txt still calls write_file(), which CMake 4.4+
    # reports as deprecated ("superseded by file(WRITE)") on every configure.
    # That is advice for KSH's maintainers — nothing here can act on it — so
    # deprecation diagnostics are switched off for exactly that project: CMake
    # runs the file below inside KSH's own scope, right after its project()
    # call. A deprecation in OUR CMake still warns. See the file for why this
    # can't simply be wrapped around the FetchContent call.
    set(CMAKE_PROJECT_KSyntaxHighlighting_INCLUDE
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/QuietThirdPartyDeprecations.cmake")
    # Link KSH statically. KDE's build settings default to shared libraries,
    # and nothing deploys libKF6SyntaxHighlighting.dll next to mdv.exe, so a
    # shared build gives an installer (and Store package) whose app fails to
    # start with "libKF6SyntaxHighlighting.dll was not found".
    #
    # This used to be static by accident: md4c's own project, added just
    # before, created the BUILD_SHARED_LIBS cache entry as OFF. When md4c
    # stopped being added as a subproject, KSH silently went back to shared.
    #
    # It has to be a cache entry, and FORCEd. KDE's KDECMakeSettings does
    # set(BUILD_SHARED_LIBS TRUE CACHE ...), which leaves an existing cache
    # entry alone but, when there is none, creates it as TRUE and discards a
    # plain variable of the same name. FORCE also corrects a TRUE already
    # sitting in an existing build directory.
    set(BUILD_SHARED_LIBS OFF CACHE BOOL
        "Build libraries static: nothing deploys their DLLs" FORCE)
    FetchContent_MakeAvailable(KSyntaxHighlighting)
    # KSH only adds the KF6:: namespaced alias on *install* (the exported
    # config does add_library(KF6::SyntaxHighlighting IMPORTED)). In-tree
    # the target is just `KF6SyntaxHighlighting`. Add the alias ourselves so
    # the ${KSH} indirection points at the same name on every platform.
    if(NOT TARGET KF6::SyntaxHighlighting)
        add_library(KF6::SyntaxHighlighting ALIAS KF6SyntaxHighlighting)
    endif()
    set(KSH KF6::SyntaxHighlighting)
else()
    # From the system package manager; if it lives elsewhere, the user
    # supplies it via -DCMAKE_PREFIX_PATH=<prefix>. See DEVELOPMENT.md,
    # "A distro without Qt 6.10 or KF6".
    find_package(KF6SyntaxHighlighting REQUIRED)
    set(KSH KF6::SyntaxHighlighting)
endif()

qt_standard_project_setup()

# Everything except main.cpp lives in an object library so the app and the test
# suite (tests/) link the very same compiled objects — the tests exercise the
# code that ships, not a second build of it. An OBJECT library (rather than a
# static one) keeps the qrc's resource initializers in the link without a
# Q_INIT_RESOURCE call.
qt_add_library(mdv_core OBJECT
    src/MainWindow.cpp
    src/AboutDialog.cpp
    src/MainWindow.h
    src/WindowsChrome.cpp
    src/WindowsChrome.h
    src/CodiconFont.cpp
    src/CodiconFont.h
    src/ChromeStyle.h
    src/DocumentView.cpp
    src/DocumentView.h
    src/JumpScrollBar.cpp
    src/JumpScrollBar.h
    src/FindBar.cpp
    src/FindBar.h
    src/OutlinePanel.cpp
    src/OverlayScrollBar.cpp
    src/OutlinePanel.h
    src/OverlayScrollBar.h
    src/EditorGroup.cpp
    src/EditorGroup.h
    src/EditorArea.cpp
    src/EditorArea.h
    src/Watermark.cpp
    src/Watermark.h
    src/TabBar.cpp
    src/TabBar.h
    src/Theme.cpp
    src/Theme.h
    src/ContentTheme.cpp
    src/ContentTheme.h
    src/UserContent.cpp
    src/UserContent.h
    src/FrontMatter.cpp
    src/FrontMatter.h
    src/FilePath.cpp
    src/FilePath.h
    src/LinkTarget.cpp
    src/LinkTarget.h
    src/LineMap.cpp
    src/LineMap.h
    src/RemoteImages.cpp
    src/TextCount.cpp
    src/TextCount.h
    src/RemoteImages.h
    src/PagePatch.cpp
    src/PagePatch.h
    src/Markdown.cpp
    src/Markdown.h
    src/Highlighter.cpp
    src/Highlighter.h
    src/TextMateGrammar.cpp
    src/TextMateGrammar.h
    src/TextMateRegex.cpp
    src/TextMateRegex.h
    src/UserGrammars.cpp
    src/UserGrammars.h
    src/PreferencesDialog.cpp
    src/PreferencesDialog.h
    src/ExternalEditor.cpp
    src/ExternalEditor.h
    resources/resources.qrc
)

# The emoji font mdv ships (see src/EmojiFont.h). macOS keeps its own emoji.
if(NOT APPLE)
    target_sources(mdv_core PRIVATE
        src/EmojiFont.cpp
        src/EmojiFont.h
        resources/emoji.qrc
    )
endif()

target_link_libraries(mdv_core PUBLIC Qt6::Widgets ${MD4C} mdv_ryml ${KSH})

target_include_directories(mdv_core PUBLIC src)

if(WIN32)
    # dwmapi: DwmSetWindowAttribute for the Win11 immersive-dark / Mica
    # titlebar opt-in. Ships with the OS since Vista; safe to link
    # unconditionally on Windows.
    target_link_libraries(mdv_core PUBLIC dwmapi)
    # shlwapi: AssocQueryString, which says what Windows edits a kind of file
    # with. shell32: ShellExecuteEx, which starts it. See src/ExternalEditor.cpp.
    target_link_libraries(mdv_core PUBLIC shlwapi shell32)
endif()

if(APPLE)
    # Launch Services, which says what app edits a kind of file. See
    # src/ExternalEditor.cpp.
    target_link_libraries(mdv_core PUBLIC "-framework CoreServices")
endif()

# Qt autogen is scoped to our own targets (rather than set globally) so the
# FetchContent md4c build doesn't inherit AUTOMOC — which would emit a stray
# C++ moc unit and trip md4c's C-only -Wdeclaration-after-statement flag.
set_target_properties(mdv_core PROPERTIES
    AUTOMOC ON
    AUTOUIC ON
    AUTORCC ON
)

qt_add_executable(mdv
    src/main.cpp
)

# Windows app icon: embed resources/mdv.rc → mdv.ico into the executable so
# Explorer, the taskbar, Start Menu shortcuts, and the Apps & Features entry
# render the app icon (without this they fall back to the generic exe icon).
# CMake autoselects windres on MinGW / rc.exe on MSVC.
if(WIN32)
    target_sources(mdv PRIVATE resources/mdv.rc)
endif()

target_link_libraries(mdv PRIVATE mdv_core)

# Bake the identity into the binary so main.cpp doesn't re-hardcode it.
target_compile_definitions(mdv PRIVATE
    MDV_ORG="${MDV_ORG}"
    MDV_APP="${PROJECT_NAME}"
    MDV_VERSION="${PROJECT_VERSION}")

set_target_properties(mdv PROPERTIES
    AUTOMOC ON
    AUTOUIC ON
    AUTORCC ON
    WIN32_EXECUTABLE ON
    MACOSX_BUNDLE ON
)

# macOS app bundle: identity, version and icon for the Info.plist CMake writes
# into build*/mdv.app. resources/icons/mdv.icns comes from
# scripts/make-icons.sh. scripts/macos-dmg.sh packs the bundle into a .dmg.
if(APPLE)
    target_sources(mdv PRIVATE resources/icons/mdv.icns)
    set_source_files_properties(resources/icons/mdv.icns PROPERTIES
        MACOSX_PACKAGE_LOCATION Resources)
    set_target_properties(mdv PROPERTIES
        # Ours, for the file types it says mdv opens.
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/resources/Info.plist.in"
        MACOSX_BUNDLE_BUNDLE_NAME "mdv"
        MACOSX_BUNDLE_GUI_IDENTIFIER "dev.gesslar.mdv"
        MACOSX_BUNDLE_ICON_FILE "mdv.icns"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
        MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
        MACOSX_BUNDLE_COPYRIGHT "Released under the 0BSD license.")
endif()

# Test suite (tests/). On by default for the dev (Debug) build, where
# `make test` runs it; off for Release so packaging builds neither compile the
# tests nor need Qt Test installed. Uses its own switch rather than CTest's
# BUILD_TESTING, which the Windows branch above forces OFF to keep the
# FetchContent'd dependencies from building theirs.
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(_mdv_tests_default ON)
else()
    set(_mdv_tests_default OFF)
endif()
option(MDV_BUILD_TESTS "Build the mdv test suite" ${_mdv_tests_default})
if(MDV_BUILD_TESTS)
    find_package(Qt6 6.10 QUIET COMPONENTS Test)
    if(Qt6Test_FOUND)
        enable_testing()
        add_subdirectory(tests)
    else()
        message(WARNING "MDV_BUILD_TESTS is ON but Qt6 Test was not found; "
                        "skipping the test suite.")
    endif()
endif()

# The benchmark (tests/benchmark.cpp). `make benchmark` runs it, from an
# optimized build of its own. Built along with the tests too, though not run,
# so that it can't stop compiling unnoticed on any system.
option(MDV_BUILD_BENCHMARK "Build the mdv benchmark" ${MDV_BUILD_TESTS})
if(MDV_BUILD_BENCHMARK)
    find_package(Qt6 6.10 QUIET COMPONENTS Test)
endif()
if(MDV_BUILD_BENCHMARK AND Qt6Test_FOUND)
    qt_add_executable(mdv_benchmark tests/benchmark.cpp)
    set_target_properties(mdv_benchmark PROPERTIES
        WIN32_EXECUTABLE OFF
        MACOSX_BUNDLE OFF
    )
    target_compile_definitions(mdv_benchmark PRIVATE
        MDV_BUILD_TYPE="${CMAKE_BUILD_TYPE}"
        MDV_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures")
    target_link_libraries(mdv_benchmark PRIVATE mdv_core Qt6::Test
        $<$<PLATFORM_ID:Windows>:psapi>)
endif()

# Linux desktop integration: install the launcher, AppStream metainfo, and a
# themed icon so the Wayland/X11 compositor can match the running window
# (app_id "dev.gesslar.mdv") to its icon, and software centers can list the app.
# On Wayland the dock icon comes ONLY from this .desktop match, never from
# QApplication::setWindowIcon(). No-op for Windows packaging.
if(UNIX AND NOT APPLE)
    include(GNUInstallDirs)

    # Generate the metainfo with version/date filled from the single source above.
    configure_file(resources/dev.gesslar.mdv.metainfo.xml.in
        ${CMAKE_CURRENT_BINARY_DIR}/dev.gesslar.mdv.metainfo.xml @ONLY)

    install(TARGETS mdv RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    install(FILES resources/dev.gesslar.mdv.desktop
        DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/dev.gesslar.mdv.metainfo.xml
        DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo)
    install(FILES resources/icons/mdv.png
        DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/512x512/apps
        RENAME dev.gesslar.mdv.png)
    # The same icon as a vector, so desktops draw it sharp at any size.
    install(FILES resources/icons/mdv.svg
        DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps
        RENAME dev.gesslar.mdv.svg)
endif()

# Windows install layout follows the Qt deploy convention:
#   <prefix>/bin/mdv.exe  + Qt6*.dll + mingw runtime DLLs + qt.conf
#   <prefix>/plugins/{platforms,styles,imageformats,...}
#   <prefix>/translations/qt_*.qm
# qt.conf in bin/ has `Prefix = ..` so the Qt runtime walks back up to find
# plugins/ and translations/. windeployqt produces exactly this shape;
# qt_generate_deploy_app_script() runs windeployqt at install time so CPack's
# staging step picks it up. CPack's NSIS template auto-points the Start Menu
# / desktop shortcut at $INSTDIR\bin\mdv.exe to match.
if(WIN32)
    # Flip the install() gate ON — until now it's been a no-op so KSH/ECM
    # didn't bake their install rules into our package. Our own install rules
    # need the real install() built-in (reachable as _install thanks to the
    # function override above).
    set(_mdv_install_enabled ON)
    install(TARGETS mdv RUNTIME DESTINATION bin)
    install(FILES resources/icons/mdv.ico DESTINATION bin)
    qt_generate_deploy_app_script(
        TARGET mdv
        OUTPUT_SCRIPT _mdv_deploy_script
        NO_UNSUPPORTED_PLATFORM_ERROR)
    install(SCRIPT ${_mdv_deploy_script})
endif()

# CPack: turn the install() rules above into .deb / .rpm. Kept in its own file
# and included last (after the install rules it packages). Linux-only today;
# see cmake/Packaging.cmake and Makefile.dist.linux.
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/Packaging.cmake)
