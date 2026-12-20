cmake_minimum_required(VERSION 3.22)

project(tc4linux_sample_markdown
  VERSION 1.0.0
  DESCRIPTION "Markdown viewer plugin sample for tc4linux"
  LANGUAGES C CXX
)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(MARKDOWN_BUILD_TESTS "Build the Catch2 test suites" ${PROJECT_IS_TOP_LEVEL})
option(MARKDOWN_WERROR "Treat compiler warnings as errors" OFF)
option(MARKDOWN_USE_INSTALLED_SDK "Use an installed tc4pluginsdk 1.x (find_package) instead of FetchContent" OFF)

# --- tc4linux-plugin-sdk ---------------------------------------------------------
# Pinned by full commit SHA: tags can move, commits cannot. This is release 1.0.0.
set(TC4_PLUGINSDK_GIT_TAG "c49251b81e75b3c96a28e90a631e1682cd1edbe6"
  CACHE STRING "tc4linux-plugin-sdk commit to fetch (release 1.0.0)")

if(MARKDOWN_USE_INSTALLED_SDK)
  find_package(tc4pluginsdk 1.0 CONFIG REQUIRED)
else()
  include(FetchContent)
  # Offline or local checkout: -DFETCHCONTENT_SOURCE_DIR_TC4PLUGINSDK=<checkout at 1.0.0>
  FetchContent_Declare(tc4pluginsdk
    GIT_REPOSITORY https://github.com/lagueux/tc4linux-plugin-sdk.git
    GIT_TAG        ${TC4_PLUGINSDK_GIT_TAG} # 1.0.0
  )
  FetchContent_MakeAvailable(tc4pluginsdk)
endif()

# --- libcmark ----------------------------------------------------------------------
# pkg-config first. Ubuntu's libcmark-dev ships a cmark CMake package whose
# import check requires /usr/bin/cmark, which lives in a different package, so
# find_package(cmark CONFIG) fails hard (QUIET or not) when that is missing.
set(MARKDOWN_CMARK "")
find_package(PkgConfig QUIET)
if(PKG_CONFIG_FOUND)
  pkg_check_modules(CMARK QUIET IMPORTED_TARGET libcmark>=0.30)
  if(CMARK_FOUND)
    set(MARKDOWN_CMARK PkgConfig::CMARK)
  endif()
endif()
if(NOT MARKDOWN_CMARK)
  # A source-built cmark under a custom prefix installs bin/cmark alongside,
  # so its CMake package's import check passes.
  find_package(cmark 0.30 CONFIG QUIET)
  if(TARGET cmark::cmark)
    set(MARKDOWN_CMARK cmark::cmark)
  endif()
endif()
if(NOT MARKDOWN_CMARK)
  find_path(MARKDOWN_CMARK_INCLUDE_DIR cmark.h)
  find_library(MARKDOWN_CMARK_LIBRARY NAMES cmark)
  if(MARKDOWN_CMARK_INCLUDE_DIR AND MARKDOWN_CMARK_LIBRARY)
    add_library(markdown_cmark_raw UNKNOWN IMPORTED)
    set_target_properties(markdown_cmark_raw PROPERTIES
      IMPORTED_LOCATION "${MARKDOWN_CMARK_LIBRARY}"
      INTERFACE_INCLUDE_DIRECTORIES "${MARKDOWN_CMARK_INCLUDE_DIR}")
    set(MARKDOWN_CMARK markdown_cmark_raw)
  endif()
endif()
if(NOT MARKDOWN_CMARK)
  message(FATAL_ERROR
    "libcmark (>= 0.30) was not found.\n"
    "  Debian/Ubuntu: sudo apt install libcmark-dev\n"
    "  Fedora:        sudo dnf install cmark-devel")
endif()

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/MarkdownWarnings.cmake")

# Pure core: Markdown in, HTML out. Depends on libcmark and the standard
# library only, never on Qt or the SDK.
add_library(markdown_core STATIC
  src/html_escape.cpp
  src/markdown_priority.cpp
  src/markdown_renderer.cpp
)
target_include_directories(markdown_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(markdown_core
  PUBLIC ${MARKDOWN_CMARK}
  PRIVATE markdown_warnings
)

# The ViewerPlugin adapter: the only place SDK types appear.
add_library(markdown_viewer STATIC
  src/heartbeat.cpp
  src/source_reader.cpp
  src/markdown_viewer_plugin.cpp
)
target_link_libraries(markdown_viewer
  PUBLIC markdown_core tc4::pluginsdk
  PRIVATE markdown_warnings
)

add_executable(markdown_plugin src/main.cpp)
set_target_properties(markdown_plugin PROPERTIES OUTPUT_NAME Markdown)
target_link_libraries(markdown_plugin PRIVATE markdown_viewer markdown_warnings)

tc4_pluginsdk_add_tc4lplugin_bundle(
  TARGET markdown_plugin
  BUNDLE_NAME Markdown
  MANIFEST "${CMAKE_CURRENT_SOURCE_DIR}/manifest.json"
  EXECUTABLE_NAME Markdown
)

if(MARKDOWN_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
