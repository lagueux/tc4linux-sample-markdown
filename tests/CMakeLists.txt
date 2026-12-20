include(FetchContent)

find_package(Catch2 3 QUIET)
if(NOT Catch2_FOUND)
  set(_markdown_fc_extra)
  if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.24)
    list(APPEND _markdown_fc_extra DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
  endif()
  # Offline: -DFETCHCONTENT_SOURCE_DIR_CATCH2=<extracted Catch2 v3.16.0>
  FetchContent_Declare(Catch2
    URL      https://github.com/catchorg/Catch2/archive/refs/tags/v3.16.0.tar.gz
    URL_HASH SHA256=0957cae5821b17ce07f0833aaa52b5137643a8382203221f363a8303c109af34
    ${_markdown_fc_extra}
  )
  FetchContent_MakeAvailable(Catch2)
endif()
include(Catch)

add_executable(markdown_tests
  priority_tests.cpp
  escape_tests.cpp
  renderer_tests.cpp
  renderer_gfm_tests.cpp
  renderer_safety_tests.cpp
  source_reader_tests.cpp
  heartbeat_tests.cpp
  viewer_plugin_tests.cpp
  wire_inprocess_tests.cpp
  wire_process_tests.cpp
  bundle_layout_tests.cpp
  adversarial_tests.cpp
)
target_include_directories(markdown_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(markdown_tests
  PRIVATE markdown_viewer Catch2::Catch2WithMain markdown_warnings
)
add_dependencies(markdown_tests markdown_plugin)
target_compile_definitions(markdown_tests PRIVATE
  MARKDOWN_BUNDLE_DIR="$<TARGET_FILE_DIR:markdown_plugin>/Markdown.tc4lplugin"
  MARKDOWN_MANIFEST_PATH="${PROJECT_SOURCE_DIR}/manifest.json"
)
# PRE_TEST discovery lists the tests when ctest runs, so a wrapper around ctest
# (for example setarch -R for TSan) also covers discovery.
catch_discover_tests(markdown_tests
  DISCOVERY_MODE PRE_TEST
  PROPERTIES LABELS "unit"
)

# QTextDocument compatibility: needs Qt6::Gui and an offscreen platform. Kept
# in its own target and label so sanitizer jobs can skip it (ctest -LE qtgui).
find_package(Qt6 QUIET COMPONENTS Gui)
if(TARGET Qt6::Gui)
  add_executable(markdown_qtgui_tests qtextdocument_tests.cpp)
  target_link_libraries(markdown_qtgui_tests
    PRIVATE markdown_core Qt6::Gui Catch2::Catch2WithMain markdown_warnings
  )
  catch_discover_tests(markdown_qtgui_tests
    DISCOVERY_MODE PRE_TEST
    PROPERTIES LABELS "qtgui" ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
  )
endif()
