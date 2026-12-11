# mdv test suite — Qt Test, one executable per area, run headless by CTest.
#
#     make test                      # build + run everything
#     build/tests/tst_markdown       # run one file directly
#     build/tests/tst_markdown -functions      # list its test cases
#     build/tests/tst_markdown headingIds      # run a single case
#
# Every test links mdv_core — the same objects the app ships — and includes
# TestSupport.h, which sandboxes QSettings and the user-themes directory so a
# run never touches the developer's real configuration.

function(mdv_add_test name)
    qt_add_executable(${name} ${name}.cpp TestSupport.h)
    set_target_properties(${name} PROPERTIES
        AUTOMOC ON
        WIN32_EXECUTABLE OFF
        MACOSX_BUNDLE OFF
    )
    target_link_libraries(${name} PRIVATE mdv_core Qt6::Test)
    add_test(NAME ${name} COMMAND ${name})
    # Headless: no display needed, and no windows flash up during a run.
    # Except on macOS: QWindowKit's macOS backend works on the native Cocoa
    # window, which the offscreen platform doesn't have, and crashes without
    # it. There the tests use the real display, so windows do flash up.
    if(APPLE)
        set(_platform cocoa)
    else()
        set(_platform offscreen)
    endif()
    set_tests_properties(${name} PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=${_platform}"
        TIMEOUT 120
    )
endfunction()

mdv_add_test(tst_markdown)
mdv_add_test(tst_highlighter)
mdv_add_test(tst_contenttheme)
mdv_add_test(tst_documentview)
mdv_add_test(tst_editor)
mdv_add_test(tst_mainwindow)
mdv_add_test(tst_preferences)
