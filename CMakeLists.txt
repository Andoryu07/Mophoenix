cmake_minimum_required(VERSION 3.16)
project(Mophoenix VERSION 0.9.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release)
endif()
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

if(MSVC)
    # Link the runtime statically so the program needs nothing installed.
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    add_compile_options(/W4 /utf-8 /permissive- /wd4244 /wd4267 /wd4100)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS NOMINMAX UNICODE _UNICODE)
else()
    add_compile_options(-Wall -Wextra -Wno-unused-parameter)
endif()

add_library(mophoenix_core STATIC
    src/core/api_3d.cpp
    src/core/api_graphics.cpp
    src/core/api_sound.cpp
    src/core/api_system.cpp
    src/core/audio.cpp
    src/core/cab.cpp
    src/core/compress.cpp
    src/core/cpu.cpp
    src/core/crowd.cpp
    src/core/gfx.cpp
    src/core/gfx3d.cpp
    src/core/machine.cpp
    src/core/packed.cpp
    src/core/png.cpp
    src/core/sis.cpp
    src/core/tracker.cpp
    src/core/util.cpp
    src/core/vmgp.cpp)
target_include_directories(mophoenix_core PUBLIC src/core)

add_executable(mpnrun tools/mpnrun.cpp)
target_link_libraries(mpnrun PRIVATE mophoenix_core)

# The demo game is assembled at build time.
add_library(mophoenix_demo STATIC tools/demo.cpp tools/paddles.cpp tools/scene3d.cpp tools/treasure.cpp)
target_include_directories(mophoenix_demo PUBLIC tools)
target_link_libraries(mophoenix_demo PUBLIC mophoenix_core)
add_executable(makedemo tools/makedemo.cpp)
target_link_libraries(makedemo PRIVATE mophoenix_demo)

# Shared by the Windows and SDL programs.
find_package(Threads REQUIRED)
add_library(mophoenix_app STATIC 
    src/app/art.cpp
    src/app/bindings.cpp
    src/app/frontend.cpp
    src/app/library.cpp
    src/app/network.cpp
    src/app/online.cpp
    src/app/painter.cpp
    src/app/report.cpp
    src/app/session.cpp
    src/app/settings.cpp
    src/app/texts.cpp)
target_include_directories(mophoenix_app PUBLIC src/app)
target_link_libraries(mophoenix_app PUBLIC mophoenix_demo Threads::Threads)
if(WIN32)
    target_link_libraries(mophoenix_app PUBLIC ws2_32 iphlpapi)
endif()

configure_file(src/version.h.in ${CMAKE_BINARY_DIR}/generated/version.h)

add_executable(mpncheck tools/mpncheck.cpp)
target_include_directories(mpncheck PRIVATE ${CMAKE_BINARY_DIR}/generated)
target_link_libraries(mpncheck PRIVATE mophoenix_app)

if(WIN32)
    add_executable(Mophoenix WIN32 src/win/main.cpp src/win/audio_out.cpp src/win/controls.cpp src/win/app.rc)
    # The .rc file embeds the manifest.
    set_target_properties(Mophoenix PROPERTIES LINK_FLAGS "/MANIFEST:NO")
    target_include_directories(Mophoenix PRIVATE ${CMAKE_BINARY_DIR}/generated installer src/win)
    target_link_libraries(Mophoenix PRIVATE mophoenix_app comdlg32 d2d1 dwmapi gdi32 ole32 shell32 uuid winmm)
endif()

# Everywhere else; on Windows only on request.
option(MOPHOENIX_SDL "Build the SDL2 program" ${UNIX})
if(MOPHOENIX_SDL)
    find_package(SDL2 REQUIRED)
    add_executable(mophoenix-sdl src/sdl/main.cpp)
    set_target_properties(mophoenix-sdl PROPERTIES OUTPUT_NAME mophoenix)
    target_include_directories(mophoenix-sdl PRIVATE ${CMAKE_BINARY_DIR}/generated)
    if(TARGET SDL2::SDL2)
        target_link_libraries(mophoenix-sdl PRIVATE mophoenix_app SDL2::SDL2)
    else()
        target_include_directories(mophoenix-sdl PRIVATE ${SDL2_INCLUDE_DIRS})
        target_link_libraries(mophoenix-sdl PRIVATE mophoenix_app ${SDL2_LIBRARIES})
    endif()

    include(GNUInstallDirs)
    install(TARGETS mophoenix-sdl RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    install(FILES installer/linux/mophoenix.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
    install(FILES installer/linux/mophoenix.xml DESTINATION ${CMAKE_INSTALL_DATADIR}/mime/packages)
    install(FILES installer/mophoenix.png DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/256x256/apps)

    set(CPACK_GENERATOR DEB TGZ)
    set(CPACK_PACKAGE_NAME mophoenix)
    set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
    set(CPACK_PACKAGE_CONTACT "Mophoenix contributors <https://github.com/Andoryu07/Mophoenix/issues>")
    set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Emulator for mophun mobile games")
    set(CPACK_PACKAGE_FILE_NAME Mophoenix-${PROJECT_VERSION}-linux-x86_64)
    set(CPACK_DEBIAN_PACKAGE_SECTION games)
    set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
    set(CPACK_STRIP_FILES ON)
    include(CPack)
endif()

enable_testing()
add_executable(core_tests tests/tests.cpp)
target_link_libraries(core_tests PRIVATE mophoenix_demo)
add_test(NAME core COMMAND core_tests)
add_executable(tests3d tests/tests3d.cpp)
target_link_libraries(tests3d PRIVATE mophoenix_demo Threads::Threads)
add_test(NAME 3d COMMAND tests3d)
add_executable(tracker_tests tests/tracker_tests.cpp)
target_link_libraries(tracker_tests PRIVATE mophoenix_demo)
add_test(NAME music COMMAND tracker_tests)
add_executable(packed_tests tests/packed_tests.cpp)
target_link_libraries(packed_tests PRIVATE mophoenix_demo)
add_test(NAME packed COMMAND packed_tests)
add_executable(installer_tests tests/installer_tests.cpp)
target_link_libraries(installer_tests PRIVATE mophoenix_core)
add_test(NAME installers COMMAND installer_tests)
add_executable(network_tests tests/network_tests.cpp)
target_link_libraries(network_tests PRIVATE mophoenix_app)
add_test(NAME network COMMAND network_tests)
add_executable(online_tests tests/online_tests.cpp)
target_link_libraries(online_tests PRIVATE mophoenix_app)
add_test(NAME online COMMAND online_tests)
add_executable(app_tests tests/app_tests.cpp)
target_link_libraries(app_tests PRIVATE mophoenix_app)
add_test(NAME app COMMAND app_tests)
add_executable(ui_tests tests/ui_tests.cpp)
target_link_libraries(ui_tests PRIVATE mophoenix_app)
add_test(NAME ui COMMAND ui_tests)
