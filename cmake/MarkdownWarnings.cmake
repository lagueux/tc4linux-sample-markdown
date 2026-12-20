include_guard(GLOBAL)

# The same warning set the SDK builds itself with. The SDK's own
# tc4_pluginsdk_warnings target only exists under FetchContent, so this
# sample defines its own.
add_library(markdown_warnings INTERFACE)
target_compile_options(markdown_warnings INTERFACE
  -Wall
  -Wextra
  -Wpedantic
  -Wshadow
  -Wnon-virtual-dtor
  -Wold-style-cast
  -Wcast-align
  -Woverloaded-virtual
  -Wconversion
  -Wsign-conversion
  -Wnull-dereference
  -Wdouble-promotion
  -Wformat=2
  -Wimplicit-fallthrough
)

if(MARKDOWN_WERROR)
  target_compile_options(markdown_warnings INTERFACE -Werror)
endif()

# GCC 12 reports a false-positive -Wrestrict on std::string at -O3.
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 13)
  target_compile_options(markdown_warnings INTERFACE -Wno-restrict)
endif()
