cmake_minimum_required(VERSION 3.16)
project(resource-dashboard VERSION 0.1.0 LANGUAGES C)

if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    message(FATAL_ERROR "This dashboard currently uses Linux system counters.")
endif()

include(GNUInstallDirs)
find_package(PkgConfig REQUIRED)
pkg_check_modules(SDL2 REQUIRED IMPORTED_TARGET sdl2)
pkg_check_modules(GIO REQUIRED IMPORTED_TARGET gio-2.0)
pkg_check_modules(PANGO REQUIRED IMPORTED_TARGET pangocairo)
find_package(OpenGL REQUIRED)

add_executable(resource-dashboard
    src/main.c
    src/settings.c
    src/spectrum.c
    src/now_playing.c
    src/dashboard_metrics.c
    src/sdl_dashboard.c
    src/sdl_cava.c
    src/sdl_glsl.c
)
target_compile_features(resource-dashboard PRIVATE c_std_99)
target_compile_definitions(resource-dashboard PRIVATE
    _GNU_SOURCE
    _XOPEN_SOURCE=700
    DASHBOARD_VERSION="${PROJECT_VERSION}"
    DASHBOARD_BUILD_SHADERS="${CMAKE_CURRENT_SOURCE_DIR}/shaders"
)
target_compile_options(resource-dashboard PRIVATE -Wall -Wextra)
target_link_libraries(resource-dashboard PRIVATE
    PkgConfig::SDL2 PkgConfig::GIO PkgConfig::PANGO OpenGL::GL m
)
install(TARGETS resource-dashboard RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
install(DIRECTORY shaders/ DESTINATION "${CMAKE_INSTALL_DATADIR}/resource-dashboard/shaders")
install(FILES packaging/resource-dashboard.desktop DESTINATION "${CMAKE_INSTALL_DATADIR}/applications")
install(FILES LICENSE DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/resource-dashboard")
