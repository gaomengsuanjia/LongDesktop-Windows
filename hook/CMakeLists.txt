add_library(ld_hook STATIC src/mouse_hook.cpp)
target_include_directories(ld_hook PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(ld_hook PRIVATE user32)
