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
    # Shape-specific documents in tests/fixtures/, opened in place.
    target_compile_definitions(${name} PRIVATE
        MDV_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
    add_test(NAME ${name} COMMAND ${name})
    # Headless: no display needed, and no windows flash up during a run.
    set_tests_properties(${name} PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        TIMEOUT 300
    )
    if(MDV_SANITIZE)
        # addr2line turns addresses into function names where LLVM's own tool
        # for it isn't installed. Everything runs a few times slower.
        set_tests_properties(${name} PROPERTIES
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen;ASAN_OPTIONS=allow_addr2line=1;UBSAN_OPTIONS=print_stacktrace=1"
            TIMEOUT 1200
        )
    endif()
endfunction()

mdv_add_test(tst_markdown)
mdv_add_test(tst_linemap)
mdv_add_test(tst_textcount)
mdv_add_test(tst_linktarget)
mdv_add_test(tst_pagepatch)
mdv_add_test(tst_highlighter)
mdv_add_test(tst_contenttheme)
mdv_add_test(tst_documentview)
mdv_add_test(tst_editor)
mdv_add_test(tst_mainwindow)
mdv_add_test(tst_memory)
mdv_add_test(tst_preferences)
mdv_add_test(tst_externaleditor)
if(NOT APPLE)
    mdv_add_test(tst_emoji)
endif()
