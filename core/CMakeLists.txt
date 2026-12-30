add_library(ld_core STATIC
  src/guard.cpp
  src/wal.cpp
  src/layout.cpp
  src/capabilities.cpp
  src/model.cpp
  src/drag.cpp
)
target_include_directories(ld_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")

if(LD_BUILD_TESTS)
  add_executable(ld_core_tests tests/test_main.cpp)
  target_link_libraries(ld_core_tests PRIVATE ld_core)
endif()
