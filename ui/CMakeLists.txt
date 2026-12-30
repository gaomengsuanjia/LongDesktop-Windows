add_library(ld_ui STATIC
  src/capability_probe.cpp
  src/renderer.cpp
  src/panel.cpp
  src/merge_overlay.cpp
)
target_include_directories(ld_ui PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_sources(ld_ui INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/panel.manifest")
target_link_libraries(ld_ui
  PUBLIC ld_core
  PRIVATE ld_shell d2d1 dwrite dcomp d3d11 dxgi dwmapi user32 gdi32 comctl32
)
