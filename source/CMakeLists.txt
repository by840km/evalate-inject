cmake_minimum_required(VERSION 3.20)
project(MinecraftUI LANGUAGES C CXX RC)
set(CMAKE_CXX_STANDARD 17)
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
 message(FATAL_ERROR "Build x64 only")
endif()
add_subdirectory(minhook)
set(IMGUI ${CMAKE_CURRENT_SOURCE_DIR}/imgui)
set(SRC ${CMAKE_CURRENT_SOURCE_DIR}/src)
# Module folders are all on the include path so headers keep their plain names.
set(MCUI_MODULES core bridge combat menu runtime boot overlay visual)
set(MCUI_INCLUDES ${SRC} ${SRC}/core ${SRC}/bridge ${SRC}/combat ${SRC}/menu ${SRC}/runtime ${SRC}/boot ${SRC}/overlay ${SRC}/visual)
add_library(MinecraftUI SHARED
 ${SRC}/runtime/ingame.cpp
 ${SRC}/overlay/overlay.cpp
 ${SRC}/visual/visuals.cpp
 ${SRC}/menu/vanish_gui.cpp ${SRC}/menu/menu_widgets.cpp ${SRC}/menu/menu_icons.cpp
 ${SRC}/core/client.cpp
 ${SRC}/combat/combat_settings.cpp ${SRC}/combat/combat.cpp
 ${SRC}/boot/manual_map_runtime.cpp
 ${IMGUI}/imgui.cpp ${IMGUI}/imgui_draw.cpp ${IMGUI}/imgui_tables.cpp ${IMGUI}/imgui_widgets.cpp
 ${IMGUI}/backends/imgui_impl_win32.cpp ${IMGUI}/backends/imgui_impl_opengl3.cpp)
target_include_directories(MinecraftUI PRIVATE ${MCUI_INCLUDES} third_party third_party/nanosvg third_party/jni third_party/jni/win32 ${IMGUI} ${IMGUI}/backends)
target_link_libraries(MinecraftUI PRIVATE minhook opengl32 dwmapi shell32 ole32 comctl32 comdlg32 windowscodecs)
set_target_properties(MinecraftUI PROPERTIES
 RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/payload"
 ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/payload"
 LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/payload")
option(MCUI_TEST_API "Enable integration-test-only controls" OFF)
if(MCUI_TEST_API)
 target_compile_definitions(MinecraftUI PRIVATE MCUI_TEST_API)
endif()
option(MCUI_BUILD_PREVIEW "Build standalone UI preview" OFF)
if(MCUI_BUILD_PREVIEW)
 add_executable(MenuPreview WIN32
  ${SRC}/preview/main_win32.cpp
  ${SRC}/menu/vanish_gui.cpp ${SRC}/menu/menu_widgets.cpp ${SRC}/menu/menu_icons.cpp
  ${SRC}/core/client.cpp ${SRC}/combat/combat_settings.cpp
  ${IMGUI}/imgui.cpp ${IMGUI}/imgui_draw.cpp ${IMGUI}/imgui_tables.cpp ${IMGUI}/imgui_widgets.cpp
  ${IMGUI}/backends/imgui_impl_win32.cpp ${IMGUI}/backends/imgui_impl_dx11.cpp)
 target_include_directories(MenuPreview PRIVATE ${MCUI_INCLUDES} third_party third_party/nanosvg ${IMGUI} ${IMGUI}/backends)
 target_link_libraries(MenuPreview PRIVATE d3d11 dxgi d3dcompiler dwmapi shell32 ole32)
 target_compile_options(MenuPreview PRIVATE /utf-8)
endif()
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/payload.rc"
 COMMAND ${CMAKE_COMMAND} "-DINPUT=$<TARGET_FILE:MinecraftUI>" "-DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/payload.rc" -P "${CMAKE_CURRENT_SOURCE_DIR}/embed.cmake"
 DEPENDS MinecraftUI "${CMAKE_CURRENT_SOURCE_DIR}/embed.cmake"
 VERBATIM)
add_executable(MinecraftLauncher WIN32
 ${SRC}/boot/launcher.cpp ${SRC}/boot/launcher_gui.cpp
 ${SRC}/boot/manual_map.cpp ${SRC}/boot/stealth.cpp
 ${SRC}/boot/xor_pack.cpp ${SRC}/boot/payload_fetch.cpp
 ${IMGUI}/imgui.cpp ${IMGUI}/imgui_draw.cpp ${IMGUI}/imgui_tables.cpp ${IMGUI}/imgui_widgets.cpp
 ${IMGUI}/backends/imgui_impl_win32.cpp ${IMGUI}/backends/imgui_impl_dx11.cpp
 "${CMAKE_CURRENT_BINARY_DIR}/payload.rc")
target_include_directories(MinecraftLauncher PRIVATE ${MCUI_INCLUDES} third_party ${IMGUI} ${IMGUI}/backends)
target_link_libraries(MinecraftLauncher PRIVATE ole32 winhttp windowscodecs d3d11 dxgi dwmapi)
if(MSVC)
 target_compile_options(MinecraftUI PRIVATE /utf-8)
 target_compile_options(MinecraftLauncher PRIVATE /utf-8)
 set_property(TARGET MinecraftUI MinecraftLauncher minhook PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()
