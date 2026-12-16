# CPack configuration — builds the OS-native installer from the very same
# install() rules `make install` uses (binary + runtime deps + desktop bits).
# Linux today produces .deb / .rpm; Windows produces an NSIS .exe installer.
#
# Driven from the per-host Makefile.dist.* include:
#     Linux:   make deb / make rpm / make dist
#     Windows: make windows / make dist  (NSIS)
#
# This file is include()d at the very end of CMakeLists.txt, AFTER the install()
# rules — CPack snapshots those rules, so whatever `make install` would lay down
# is exactly what lands inside the packages.

# Common metadata. Both per-OS branches reuse these; keeps the package's
# name/version/vendor/contact consistent across formats.
set(CPACK_PACKAGE_NAME mdv)
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "${PROJECT_DESCRIPTION}")
set(CPACK_PACKAGE_DESCRIPTION
    "mdv is a fast, offline desktop viewer for Markdown files, with syntax-\
highlighted code blocks and themeable rendering.")
set(CPACK_PACKAGE_VENDOR ${MDV_ORG})
set(CPACK_PACKAGE_CONTACT "Brian M. Workman <bmw@gesslar.dev>")
set(CPACK_PACKAGE_HOMEPAGE_URL "https://github.com/gesslar/mdv")
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_SOURCE_DIR}/LICENSE.txt")

if(UNIX AND NOT APPLE)
    # Packages install under /usr (not CMake's /usr/local default) so the binary
    # is /usr/bin/mdv and the .desktop/icon sit at the standard XDG paths the
    # desktop environment actually scans.
    set(CPACK_PACKAGING_INSTALL_PREFIX /usr)

    # --- Debian (.deb) --------------------------------------------------------
    #
    # Runtime deps are hand-listed with Debian/Ubuntu package names. We do NOT
    # use CPACK_DEBIAN_PACKAGE_SHLIBDEPS: it shells out to dpkg-shlibdeps
    # (dpkg-dev), and run on a non-Debian host it resolves THIS distro's soname
    # packages — wrong names for a .deb. Keep this list in step with the link
    # line in CMakeLists.txt (DEVELOPMENT.md lists the matching dev packages).
    #
    # The Qt minimum is the floor in CMakeLists.txt's find_package(Qt6 ...): the
    # release .deb is built on the oldest release we support (docker/Dockerfile.deb),
    # whose Qt is that floor, so the binary needs nothing newer. md4c is not
    # listed: it is compiled into mdv (see CMakeLists.txt).
    set(CPACK_DEBIAN_PACKAGE_DEPENDS
        "libqt6widgets6 (>= 6.10), libkf6syntaxhighlighting6")
    set(CPACK_DEBIAN_PACKAGE_SECTION text)
    set(CPACK_DEBIAN_PACKAGE_PRIORITY optional)
    # Overridden from DEB-DEFAULT (mdv_<v>_amd64.deb) so every artifact reads
    # mdv-<v>-x86_64.<ext>, matching the AppImage/flatpak. FILENAME only — the
    # embedded control Architecture stays "amd64" (Debian-correct), and dpkg/apt
    # install off that metadata, not the name. The build is pinned x86_64 (docker/),
    # so the literal arch token is safe.
    set(CPACK_DEBIAN_FILE_NAME "mdv-${CPACK_PACKAGE_VERSION}-x86_64.deb")

    # --- RPM (.rpm) -----------------------------------------------------------
    #
    # rpmbuild's automatic dependency generator derives Requires from the linked
    # .so files, and it's run on/for an RPM distro so those soname deps are
    # correct — no hand-listing needed here.
    set(CPACK_RPM_PACKAGE_LICENSE "0BSD")
    set(CPACK_RPM_PACKAGE_GROUP "Applications/Text")
    set(CPACK_RPM_PACKAGE_URL "${CPACK_PACKAGE_HOMEPAGE_URL}")
    # The distro tag (".fc45" on Fedora 45; empty where rpm defines none) goes
    # in both places a release-specific package needs it:
    #   - the metadata: Release becomes "1.fc45", so dnf knows which Fedora a
    #     package was built for and prefers the newer one on a system upgrade;
    #   - the FILENAME, so the per-release packages `make linux` builds can sit
    #     side by side in dist/ and on the release page.
    set(CPACK_RPM_PACKAGE_RELEASE_DIST ON)
    set(MDV_RPM_DIST "")
    find_program(MDV_RPM_EXECUTABLE rpm)
    if(MDV_RPM_EXECUTABLE)
        execute_process(
            COMMAND "${MDV_RPM_EXECUTABLE}" --eval "%{?dist}"
            OUTPUT_VARIABLE MDV_RPM_DIST
            OUTPUT_STRIP_TRAILING_WHITESPACE
            ERROR_QUIET)
    endif()
    string(REGEX REPLACE "^\\." "" MDV_RPM_DIST "${MDV_RPM_DIST}")
    if(MDV_RPM_DIST)
        set(MDV_RPM_DIST "-${MDV_RPM_DIST}")
    endif()
    # Overridden from RPM-DEFAULT (mdv-<v>-1.fc45.x86_64.rpm) to match the shared
    # mdv-<v>-x86_64.<ext> shape, with the distro tag slotted in when there is
    # one: mdv-<v>-fc45-x86_64.rpm. FILENAME only — the NVR lives in the
    # embedded metadata, untouched by this.
    set(CPACK_RPM_FILE_NAME
        "mdv-${CPACK_PACKAGE_VERSION}${MDV_RPM_DIST}-x86_64.rpm")
    # CPackRPM doesn't fall back to CPACK_PACKAGE_DESCRIPTION (the DEB generator
    # does), so without this the %description is CPack's "created using CPack"
    # boilerplate. Point it at the same text the .deb uses.
    set(CPACK_RPM_PACKAGE_DESCRIPTION "${CPACK_PACKAGE_DESCRIPTION}")
    # The %changelog is what a software centre prints under "Update Details".
    # Left unset, CPackRPM writes its stock entry, which names the generator's
    # author and says no changelog was provided. mdv keeps its release notes on
    # GitHub, so the entry is generated: one line, for this version, linking to
    # them. rpm wants the date as "Tue Dec 15 2026" and checks the weekday, so
    # it is formatted from MDV_RELEASE_DATE by date(1) in the C locale.
    execute_process(
        COMMAND "${CMAKE_COMMAND}" -E env LC_ALL=C
                date -u -d "${MDV_RELEASE_DATE}" "+%a %b %d %Y"
        OUTPUT_VARIABLE MDV_RPM_CHANGELOG_DATE
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET)
    if(MDV_RPM_CHANGELOG_DATE)
        set(MDV_RPM_CHANGELOG "${CMAKE_BINARY_DIR}/rpm-changelog")
        file(WRITE "${MDV_RPM_CHANGELOG}"
            "* ${MDV_RPM_CHANGELOG_DATE} ${CPACK_PACKAGE_CONTACT} - ${CPACK_PACKAGE_VERSION}-1\n"
            "- Release notes: ${CPACK_PACKAGE_HOMEPAGE_URL}/releases/tag/v${CPACK_PACKAGE_VERSION}\n")
        set(CPACK_RPM_CHANGELOG_FILE "${MDV_RPM_CHANGELOG}")
    endif()

    include(CPack)
endif()

if(WIN32)
    # No CPack on Windows. CPack's bundled NSIS template hard-codes
    # `RequestExecutionLevel admin`, which means every install asks for UAC
    # whether the user wants a per-user install or not. We want the user to
    # *choose* between per-user (no admin, AppData) and per-machine (admin,
    # Program Files) — the same posture electron-builder exposes with
    # oneClick:false + allowElevation:true. CPack's template isn't
    # parameterisable enough to layer that on, so we drive makensis directly
    # against our own slim cmake/mdv.nsi.in template, which hand-rolls that
    # choice (a custom nsDialogs page + manual `runas` elevation — deliberately
    # NOT MultiUser.nsh; see the rationale in that file).
    #
    # Pipeline:
    #   1. cmake --install $RELEASE_DIR --prefix <stage>
    #      → stages mdv.exe + Qt runtime + plugins + icon under <stage>
    #        using the install() rules in the main CMakeLists.txt
    #   2. configure_file(cmake/mdv.nsi.in build/mdv.nsi)
    #      → bakes PROJECT_VERSION / vendor / homepage etc. into the script
    #   3. makensis -DSTAGE_DIR=<stage> -DOUTFILE=<artifact> build/mdv.nsi
    #      → produces the .exe
    #
    # The package_nsis target wires all three into a single cmake --build
    # invocation. Driven from Makefile.dist.windows.
    # NSIS's installer registers its prefix at HKLM\SOFTWARE\NSIS (default
    # value, e.g. "C:\Program Files (x86)\NSIS"). Reading the registry is
    # both more robust than guessing Program Files and sidesteps the env-var-
    # with-parens problem: $ENV{ProgramFiles(x86)} is a CMP0053-NEW syntax
    # error (raw `(` and `)` aren't valid in a variable name), and writing
    # $ENV{ProgramFiles\(x86\)} works but reads oddly enough that Greptile
    # flagged it on PR #11. The plain $ENV{ProgramFiles} hint stays as a
    # fallback in case NSIS was installed without writing the registry key.
    find_program(MAKENSIS_EXECUTABLE makensis
        HINTS
            "[HKEY_LOCAL_MACHINE\\SOFTWARE\\NSIS]"
            "[HKEY_LOCAL_MACHINE\\SOFTWARE\\WOW6432Node\\NSIS]"
            "$ENV{ProgramFiles}/NSIS"
        PATH_SUFFIXES Bin)
    if(NOT MAKENSIS_EXECUTABLE)
        message(WARNING
            "makensis not found: `make windows` will fail. Install NSIS 3.x "
            "(choco install nsis) and ensure NSIS\\Bin is on PATH.")
    endif()

    set(MDV_NSIS_TEMPLATE "${CMAKE_CURRENT_SOURCE_DIR}/cmake/mdv.nsi.in")
    set(MDV_NSIS_SCRIPT   "${CMAKE_BINARY_DIR}/mdv.nsi")
    set(MDV_NSIS_STAGE    "${CMAKE_BINARY_DIR}/_nsi_stage")
    # MDV_PACKAGE_OUTPUT_DIR is set by Makefile.dist.windows to the project's
    # DIST_DIR (dist/). Default to the build dir so manual cmake --build
    # invocations land somewhere sensible.
    if(NOT MDV_PACKAGE_OUTPUT_DIR)
        set(MDV_PACKAGE_OUTPUT_DIR "${CMAKE_BINARY_DIR}")
    endif()
    set(MDV_PACKAGE_FILE
        "${MDV_PACKAGE_OUTPUT_DIR}/mdv-${PROJECT_VERSION}-win64.exe")

    # The .ico and license paths get baked into the script. configure_file()
    # writes the .nsi at configure time; cache invalidation is automatic when
    # the .in template or any @VAR@ changes.
    set(MDV_ICON_PATH    "${CMAKE_SOURCE_DIR}/resources/icons/mdv.ico")
    set(MDV_LICENSE_PATH "${CMAKE_SOURCE_DIR}/LICENSE.txt")
    configure_file("${MDV_NSIS_TEMPLATE}" "${MDV_NSIS_SCRIPT}" @ONLY)

    add_custom_target(package_nsis
        # Wipe-and-fill the staging dir so leftover files from a previous run
        # don't sneak into the installer.
        COMMAND ${CMAKE_COMMAND} -E rm -rf "${MDV_NSIS_STAGE}"
        COMMAND ${CMAKE_COMMAND} --install "${CMAKE_BINARY_DIR}"
                --prefix "${MDV_NSIS_STAGE}" --config Release
        COMMAND ${CMAKE_COMMAND} -E make_directory "${MDV_PACKAGE_OUTPUT_DIR}"
        COMMAND "${MAKENSIS_EXECUTABLE}"
                "-DSTAGE_DIR=${MDV_NSIS_STAGE}"
                "-DOUTFILE=${MDV_PACKAGE_FILE}"
                "${MDV_NSIS_SCRIPT}"
        DEPENDS mdv
        COMMENT "Packaging mdv ${PROJECT_VERSION} as NSIS installer"
        VERBATIM)

    # The Microsoft Store package. Same staged tree as the installer, packed
    # straight into an .msix with the Windows SDK's makeappx — no installer is
    # run or captured. Built unsigned; the Store signs it on submission. The
    # tools are looked up when the target runs (cmake/MakeMsix.cmake), so a
    # machine without the Windows SDK still configures and builds the rest.
    set(MDV_MSIX_STAGE "${CMAKE_BINARY_DIR}/_msix_stage")
    set(MDV_MSIX_FILE
        "${MDV_PACKAGE_OUTPUT_DIR}/mdv-${PROJECT_VERSION}-x64.msix")
    add_custom_target(package_msix
        COMMAND ${CMAKE_COMMAND} -E rm -rf "${MDV_MSIX_STAGE}"
        COMMAND ${CMAKE_COMMAND} --install "${CMAKE_BINARY_DIR}"
                --prefix "${MDV_MSIX_STAGE}" --config Release
        COMMAND ${CMAKE_COMMAND}
                "-DSTAGE_DIR=${MDV_MSIX_STAGE}"
                "-DMANIFEST_IN=${CMAKE_SOURCE_DIR}/scripts/msix/AppxManifest.xml.in"
                "-DASSETS_DIR=${CMAKE_SOURCE_DIR}/scripts/msix/Assets"
                "-DWORK_DIR=${CMAKE_BINARY_DIR}/_msix_work"
                "-DMSIX_VERSION=${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}.${PROJECT_VERSION_PATCH}.0"
                "-DOUTFILE=${MDV_MSIX_FILE}"
                "-DCOMPILER_ID=${CMAKE_CXX_COMPILER_ID}"
                -P "${CMAKE_SOURCE_DIR}/cmake/MakeMsix.cmake"
        DEPENDS mdv
        COMMENT "Packaging mdv ${PROJECT_VERSION} as MSIX"
        VERBATIM)
endif()
