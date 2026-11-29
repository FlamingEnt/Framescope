# SPDX-License-Identifier: Apache-2.0
include(FetchContent)
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()

# SDK-only consumers configure with -DFRAMESCOPE_BUILD_VIEWER=OFF.
find_package(SDL3 3.2.10 CONFIG QUIET)
if(NOT TARGET SDL3::SDL3)
    set(SDL_SHARED OFF CACHE BOOL "Build SDL as a shared library")
    set(SDL_STATIC ON CACHE BOOL "Build SDL as a static library")
    set(SDL_TEST_LIBRARY OFF CACHE BOOL "Build SDL test support")
    set(SDL_TESTS OFF CACHE BOOL "Build SDL tests")
    set(SDL_EXAMPLES OFF CACHE BOOL "Build SDL examples")
    FetchContent_Declare(fs_sdl
        URL https://codeload.github.com/libsdl-org/SDL/tar.gz/refs/tags/release-3.2.10
        URL_HASH SHA256=8a6ddc3e70de897f7921da275ac71e375de89dad802aa2932649d1fea9068478)
    FetchContent_MakeAvailable(fs_sdl)
endif()

FetchContent_Declare(fs_imgui
    URL https://codeload.github.com/ocornut/imgui/tar.gz/refs/tags/v1.91.9b-docking
    URL_HASH SHA256=466fdef9b18de15f0bb6e288e3d00ffa3d82200ec458ce5e4f724a161d9528a5)
FetchContent_Declare(fs_implot
    URL https://codeload.github.com/epezent/implot/tar.gz/refs/tags/v0.17
    URL_HASH SHA256=0aa3ff4fb97e553608e6758e77980eedf01745628fe6c025e647f941ae674127)
FetchContent_MakeAvailable(fs_imgui fs_implot)

add_library(framescope_gui_deps STATIC
    ${fs_imgui_SOURCE_DIR}/imgui.cpp
    ${fs_imgui_SOURCE_DIR}/imgui_draw.cpp
    ${fs_imgui_SOURCE_DIR}/imgui_tables.cpp
    ${fs_imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${fs_imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
    ${fs_imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp
    ${fs_implot_SOURCE_DIR}/implot.cpp
    ${fs_implot_SOURCE_DIR}/implot_items.cpp)
target_include_directories(framescope_gui_deps SYSTEM PUBLIC
    ${fs_imgui_SOURCE_DIR} ${fs_imgui_SOURCE_DIR}/backends ${fs_implot_SOURCE_DIR})
target_compile_features(framescope_gui_deps PUBLIC cxx_std_17)
target_link_libraries(framescope_gui_deps PUBLIC SDL3::SDL3 PRIVATE ${CMAKE_DL_LIBS})
if(APPLE)
    find_library(FS_OPENGL_FRAMEWORK OpenGL REQUIRED)
    target_link_libraries(framescope_gui_deps PRIVATE "${FS_OPENGL_FRAMEWORK}")
endif()

add_executable(framescope_viewer main.cpp)
target_compile_features(framescope_viewer PRIVATE cxx_std_17)
target_link_libraries(framescope_viewer PRIVATE framescope_viewer_core framescope_gui_deps)
