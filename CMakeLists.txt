cmake_minimum_required(VERSION 3.18)
project(StarlightNative LANGUAGES C CXX)

if(NOT ANDROID OR NOT ANDROID_ABI STREQUAL "arm64-v8a")
    message(FATAL_ERROR "Use the Android NDK with -DANDROID_ABI=arm64-v8a")
endif()
if(NOT CMAKE_SYSTEM_VERSION EQUAL 24)
    message(FATAL_ERROR "Use -DANDROID_PLATFORM=android-24")
endif()
if(NOT ANDROID_STL STREQUAL "c++_static")
    message(FATAL_ERROR "Use -DANDROID_STL=c++_static")
endif()

set(IMGUI "${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui")
set(GLUE "${CMAKE_ANDROID_NDK}/sources/android/native_app_glue")
add_library(starlight SHARED
    native/main.cpp
    native/panel.cpp
    "${GLUE}/android_native_app_glue.c"
    "${IMGUI}/imgui.cpp"
    "${IMGUI}/imgui_draw.cpp"
    "${IMGUI}/imgui_tables.cpp"
    "${IMGUI}/imgui_widgets.cpp"
    "${IMGUI}/backends/imgui_impl_android.cpp"
    "${IMGUI}/backends/imgui_impl_opengl3.cpp"
    native/Android_draw/GlassBackend.cpp
    native/Android_draw/glasmio_glass.cpp
    native/ytbl/BezierPath.cpp native/ytbl/ColorAdapter.cpp
    native/ytbl/Context.cpp native/ytbl/Dialog.cpp
    native/ytbl/GlassPanel.cpp native/ytbl/Icons.cpp
    native/ytbl/PillButton.cpp native/ytbl/PopupMenu.cpp
    native/ytbl/Runtime.cpp native/ytbl/Shaders.cpp
    native/ytbl/Slider.cpp native/ytbl/SpineSolver.cpp
    native/ytbl/SpringSim.cpp native/ytbl/TabBar.cpp
    native/ytbl/Toggle.cpp
)
set_target_properties(starlight PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED YES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
target_include_directories(starlight PRIVATE native "${GLUE}" "${IMGUI}" "${IMGUI}/backends")
target_compile_definitions(starlight PRIVATE IMGUI_IMPL_OPENGL_ES3)
target_compile_options(starlight PRIVATE -ffunction-sections -fdata-sections
    $<$<COMPILE_LANGUAGE:CXX>:-fvisibility=hidden>)
target_link_options(starlight PRIVATE -Wl,--gc-sections,--no-undefined,--exclude-libs,ALL
    -Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/packaging/starlight.exports
    -Wl,-z,max-page-size=16384,-z,common-page-size=16384)
target_link_libraries(starlight PRIVATE android log EGL GLESv3 dl)
