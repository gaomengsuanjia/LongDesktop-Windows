configure_file(version.rc.in "${CMAKE_CURRENT_BINARY_DIR}/version.rc" @ONLY)

add_executable(LongDesktop WIN32
  "${CMAKE_CURRENT_BINARY_DIR}/version.rc"
  src/main.cpp
  src/application.cpp
  src/context.cpp
  src/index.cpp
  src/merge_flow.cpp
  src/restore_flow.cpp
)
target_include_directories(LongDesktop PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(LongDesktop
  PRIVATE ld_core ld_shell ld_hook ld_ui user32 shell32 ole32 oleaut32 oleacc gdi32 dwmapi
)
# Keep /subsystem:windows (no console window for the resident process) while
# using the standard main() entry; --status attaches to a parent console itself.
target_link_options(LongDesktop PRIVATE /ENTRY:mainCRTStartup)

if(LD_BUILD_TESTS)
  add_executable(ld_shortcut_tests tests/shortcuts.cpp
    src/context.cpp src/index.cpp src/merge_flow.cpp src/restore_flow.cpp)
  target_include_directories(ld_shortcut_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
  target_link_libraries(ld_shortcut_tests PRIVATE ld_shell ld_core)
endif()
