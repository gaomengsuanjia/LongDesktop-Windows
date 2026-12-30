add_library(ld_shell STATIC
  src/paths.cpp
  src/known_folders.cpp
  src/desktop_fs.cpp
  src/sha256.cpp
  src/desktop_probe.cpp
  src/shell_link.cpp
  src/icon_writer.cpp
  src/wal_disk.cpp
  src/shared_hidden.cpp
  src/launcher.cpp
  src/shortcuts.cpp
  src/tray_icon.cpp
  src/autostart.cpp
)
target_include_directories(ld_shell PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(ld_shell
  PUBLIC ld_core
  PRIVATE shell32 ole32 oleaut32 oleacc comctl32 gdi32 user32 dwmapi shlwapi uuid
)
