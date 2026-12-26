# A1Edit with CMake: the same app and tests as a1edit.pro, for
# Windows (MSVC), macOS (an .app bundle) and Linux. qmake keeps working;
# this file reads the same sources, QML, shaders and assets by name.
#
#   cmake -S . -B build-cmake -DCMAKE_BUILD_TYPE=Release
#   cmake --build build-cmake --parallel
#   ctest --test-dir build-cmake --output-on-failure
#
# FFmpeg comes from pkg-config when it's there (Linux, Homebrew, MSYS2);
# otherwise point FFMPEG_ROOT at a folder with include/ and lib/ (the
# shared builds from BtbN or gyan.dev on Windows).
cmake_minimum_required(VERSION 3.21)
# The version lives in VERSION (Semantic Versioning, such as 0.0.1-beta);
# CMake's project version takes only its numbers.
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" A1EDIT_VERSION LIMIT_COUNT 1)
string(REGEX MATCH "^[0-9]+\\.[0-9]+\\.[0-9]+" A1EDIT_VERSION_NUMBER "${A1EDIT_VERSION}")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION")
project(a1edit VERSION ${A1EDIT_VERSION_NUMBER} LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release)
endif()

option(A1EDIT_TESTS "Build the unit tests" ON)
# Packages check for updates (updater.h); bin/package-* turn it on, so a
# development build never asks the network.
option(A1EDIT_UPDATES "Check for updates (packaged builds)" OFF)

if(MSVC)
    # Symbols for Release too (a .pdb beside each binary, nothing in the
    # binary itself): a crash then names its function, not just an address.
    # /Z7 keeps them in each object, so parallel compiles share no .pdb;
    # with them timeline.cpp passes the 65 536 sections of a plain .obj.
    add_compile_options(/Z7 /bigobj)
    add_link_options(/DEBUG /OPT:REF /OPT:ICF)
endif()

set(QT_NO_PRIVATE_MODULE_WARNING ON) # rhi headers are Qt private; I pin Qt in CI
find_package(Qt6 6.5 REQUIRED COMPONENTS Core Gui Qml Quick QuickControls2 Multimedia Concurrent ShaderTools Network)
# Qt 6.10 and later want private modules asked for by name.
find_package(Qt6 QUIET COMPONENTS GuiPrivate MultimediaPrivate QuickPrivate Svg)
if(A1EDIT_TESTS)
    find_package(Qt6 REQUIRED COMPONENTS Test)
endif()
qt_standard_project_setup()

# ---- FFmpeg -------------------------------------------------------------------
set(FFMPEG_ROOT "" CACHE PATH "FFmpeg install with include/ and lib/, when pkg-config can't find it")
set(FFMPEG_LIBRARIES avformat avcodec avutil swscale swresample)
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND AND NOT FFMPEG_ROOT)
    pkg_check_modules(FFMPEG IMPORTED_TARGET libavformat libavcodec libavutil libswscale libswresample)
endif()
if(TARGET PkgConfig::FFMPEG)
    add_library(a1edit_ffmpeg INTERFACE)
    target_link_libraries(a1edit_ffmpeg INTERFACE PkgConfig::FFMPEG)
else()
    # With FFMPEG_ROOT set, only there: CMake looks in CMAKE_PREFIX_PATH
    # before HINTS, and Qt's own folder (the usual prefix path on macOS)
    # holds the FFmpeg its multimedia plugin uses, another major version.
    # FFmpeg 8 headers linked against those libraries build, then decode
    # wrongly (seen on an M3 Pro: 31 tests failed).
    if(FFMPEG_ROOT)
        set(FFMPEG_SEARCH NO_DEFAULT_PATH)
    else()
        set(FFMPEG_SEARCH)
    endif()
    find_path(FFMPEG_INCLUDE_DIR libavformat/avformat.h HINTS "${FFMPEG_ROOT}/include" ${FFMPEG_SEARCH})
    if(NOT FFMPEG_INCLUDE_DIR)
        message(FATAL_ERROR "FFmpeg headers not found: install FFmpeg's development files or set FFMPEG_ROOT")
    endif()
    add_library(a1edit_ffmpeg INTERFACE)
    target_include_directories(a1edit_ffmpeg INTERFACE "${FFMPEG_INCLUDE_DIR}")
    foreach(name IN LISTS FFMPEG_LIBRARIES)
        find_library(FFMPEG_${name}_LIBRARY NAMES ${name} HINTS "${FFMPEG_ROOT}/lib" ${FFMPEG_SEARCH})
        if(NOT FFMPEG_${name}_LIBRARY)
            message(FATAL_ERROR "FFmpeg library ${name} not found: set FFMPEG_ROOT")
        endif()
        target_link_libraries(a1edit_ffmpeg INTERFACE "${FFMPEG_${name}_LIBRARY}")
    endforeach()
endif()

# ---- Sources ------------------------------------------------------------------
set(SRC "${CMAKE_CURRENT_SOURCE_DIR}/src")
file(GLOB A1EDIT_SOURCES CONFIGURE_DEPENDS "${SRC}/*.cpp" "${SRC}/*.h")
list(REMOVE_ITEM A1EDIT_SOURCES "${SRC}/main.cpp")
# Objective-C++ for the macOS-only parts (loopback_mac.mm: ScreenCaptureKit).
if(APPLE)
    enable_language(OBJCXX)
    file(GLOB A1EDIT_MM_SOURCES CONFIGURE_DEPENDS "${SRC}/*.mm")
    list(APPEND A1EDIT_SOURCES ${A1EDIT_MM_SOURCES})
endif()

# Everything but main.cpp, shared by the app and the test binary.
add_library(a1edit_core STATIC ${A1EDIT_SOURCES})
target_include_directories(a1edit_core PUBLIC "${SRC}")
if(A1EDIT_UPDATES)
    set_source_files_properties("${SRC}/updater.cpp" PROPERTIES COMPILE_DEFINITIONS A1EDIT_UPDATES)
endif()
# Vulkan's headers where the system has none (the Windows build): with them
# the interface can try Vulkan before drawing on the CPU (main.cpp).
set(VULKAN_HEADERS_DIR "" CACHE PATH "Folder holding vulkan/vulkan.h, if not on the include path")
if(VULKAN_HEADERS_DIR)
    target_include_directories(a1edit_core PUBLIC "${VULKAN_HEADERS_DIR}")
endif()
target_link_libraries(a1edit_core PUBLIC
    Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::Multimedia Qt6::Concurrent Qt6::Network a1edit_ffmpeg)
if(TARGET Qt6::GuiPrivate)
    target_link_libraries(a1edit_core PUBLIC Qt6::GuiPrivate)
endif()
# The cursor Qt picks at a point (TrimCursors::cursorShapeAt), for tests.
if(TARGET Qt6::QuickPrivate)
    target_link_libraries(a1edit_core PUBLIC Qt6::QuickPrivate)
    target_compile_definitions(a1edit_core PUBLIC A1EDIT_QUICK_PRIVATE)
endif()
if(TARGET Qt6::MultimediaPrivate)
    target_link_libraries(a1edit_core PUBLIC Qt6::MultimediaPrivate)
endif()
if(TARGET Qt6::Svg)
    target_link_libraries(a1edit_core PUBLIC Qt6::Svg)
    target_compile_definitions(a1edit_core PUBLIC A1EDIT_SVG)
endif()
# The desktop portal file chooser is a Linux thing; macOS and Windows use
# Qt Quick's native dialogs.
if(UNIX AND NOT APPLE)
    find_package(Qt6 REQUIRED COMPONENTS DBus)
    target_link_libraries(a1edit_core PUBLIC Qt6::DBus)
    target_compile_definitions(a1edit_core PUBLIC A1EDIT_PORTAL)
    # The X11 global shortcut (globalshortcut.cpp) grabs its key with xcb.
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(XCB QUIET IMPORTED_TARGET xcb)
        if(XCB_FOUND)
            target_link_libraries(a1edit_core PUBLIC PkgConfig::XCB)
            target_compile_definitions(a1edit_core PUBLIC A1EDIT_XCB)
        endif()
        # Scrubbing past the screen edge locks the pointer (pointerscrub.cpp).
        pkg_check_modules(WAYLAND_CLIENT QUIET IMPORTED_TARGET wayland-client)
        if(WAYLAND_CLIENT_FOUND)
            target_link_libraries(a1edit_core PUBLIC PkgConfig::WAYLAND_CLIENT)
            target_compile_definitions(a1edit_core PUBLIC A1EDIT_WAYLAND)
        endif()
    endif()
endif()
if(WIN32)
    target_link_libraries(a1edit_core PUBLIC user32 dxgi ole32 psapi)
endif()
if(APPLE)
    # ScreenCaptureKit is weak: it exists from macOS 12.3, its audio from 13.
    target_link_libraries(a1edit_core PUBLIC "-framework Carbon" "-framework CoreGraphics" "-framework ApplicationServices"
                          "-framework CoreMedia" "-framework Foundation" "-framework AppKit" "-framework Metal" "-framework IOKit"
                          "-framework ImageIO" "-framework CoreFoundation"
                          "-framework UniformTypeIdentifiers" "-weak_framework ScreenCaptureKit")
    set_source_files_properties(${A1EDIT_MM_SOURCES} PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
endif()
# Camera RAW SDKs (src/rawsdk.h), each built in when its folder is given.
set(BRAW_SDK_DIR "$ENV{BRAW_SDK_DIR}" CACHE PATH "Blackmagic RAW SDK folder (with Include/), for .braw")
set(R3DSDK_DIR "$ENV{R3DSDK_DIR}" CACHE PATH "RED R3D SDK folder (with Include/ and Lib/), for .r3d")
if(BRAW_SDK_DIR)
    target_sources(a1edit_core PRIVATE "${BRAW_SDK_DIR}/Include/BlackmagicRawAPIDispatch.cpp")
    target_include_directories(a1edit_core PUBLIC "${BRAW_SDK_DIR}/Include")
    target_compile_definitions(a1edit_core PUBLIC A1EDIT_BRAW)
    target_link_libraries(a1edit_core PUBLIC ${CMAKE_DL_LIBS})
endif()
if(R3DSDK_DIR)
    file(GLOB R3D_LIBS "${R3DSDK_DIR}/Lib/linux64/libR3DSDKPIC*.a")
    target_include_directories(a1edit_core PUBLIC "${R3DSDK_DIR}/Include")
    target_compile_definitions(a1edit_core PUBLIC A1EDIT_R3D)
    target_link_libraries(a1edit_core PUBLIC ${R3D_LIBS} ${CMAKE_DL_LIBS})
endif()
if(MSVC)
    # Sources are UTF-8 (the × and · in labels), and FFmpeg's headers want
    # the C99 macros MSVC hides by default.
    target_compile_options(a1edit_core PUBLIC /utf-8 /permissive- /Zc:__cplusplus)
    target_compile_definitions(a1edit_core PUBLIC NOMINMAX _USE_MATH_DEFINES __STDC_CONSTANT_MACROS)
endif()

# ---- Resources: QML, shaders, catalogs, looks, templates -------------------------
# qmldir is written here as qmake writes it: Style and Ui are singletons,
# every other .qml file is a component.
file(GLOB QML_FILES CONFIGURE_DEPENDS "${SRC}/qml/*.qml")
set(QMLDIR_TEXT "singleton Style 1.0 Style.qml\nsingleton Ui 1.0 Ui.qml\n")
foreach(file IN LISTS QML_FILES)
    get_filename_component(component "${file}" NAME_WE)
    if(NOT component MATCHES "^(Style|Ui|Main)$")
        string(APPEND QMLDIR_TEXT "${component} 1.0 ${component}.qml\n")
    endif()
endforeach()
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/qmldir" CONTENT "${QMLDIR_TEXT}")
set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/qmldir" PROPERTIES QT_RESOURCE_ALIAS "qml/qmldir")

file(GLOB I18N_FILES CONFIGURE_DEPENDS "${SRC}/i18n/*.json")
file(GLOB TEMPLATE_FILES CONFIGURE_DEPENDS "${SRC}/templates/*.json")
file(GLOB LOOK_FILES CONFIGURE_DEPENDS "${SRC}/looks/*.cube")
file(GLOB MODEL_FILES CONFIGURE_DEPENDS "${SRC}/models/*.xml") # the face cascade (facefind.cpp)
file(GLOB BENCH_FILES CONFIGURE_DEPENDS "${SRC}/bench/*.mp4") # the first-start benchmark (machinebench.cpp)
file(GLOB FONT_FILES CONFIGURE_DEPENDS "${SRC}/fonts/*.ttf") # the interface's fonts (interfacefont.cpp)
file(GLOB SHADER_FILES CONFIGURE_DEPENDS "${SRC}/shaders/*.vert" "${SRC}/shaders/*.frag")
set(DATA_FILES ${I18N_FILES} ${TEMPLATE_FILES} ${LOOK_FILES} ${MODEL_FILES} ${BENCH_FILES} ${FONT_FILES} "${SRC}/skill/SKILL.md" "${SRC}/icon.svg")
set(ASSET_FILES ${QML_FILES} ${DATA_FILES})

# Resources go on each executable so nothing depends on static
# initializers surviving the link. Each gets its own names: two targets
# sharing one generated qrc_*.cpp race to write it in a parallel build.
#
# COMPILED_QML (the app): the .qml files go in as a QML module instead, so
# qmlcachegen turns them into bytecode at build time, as qmake's
# qtquickcompiler does. Added as plain resources, all of them were compiled
# on the GUI thread at every first start after an install, before the
# window showed. The module serves the same paths (:/qml/Main.qml) and
# writes the same qmldir.
function(a1edit_add_resources target)
    if("COMPILED_QML" IN_LIST ARGN)
        foreach(file IN LISTS QML_FILES)
            get_filename_component(name "${file}" NAME)
            set_property(SOURCE "${file}" PROPERTY QT_RESOURCE_ALIAS "${name}")
        endforeach()
        set_source_files_properties("${SRC}/qml/Style.qml" "${SRC}/qml/Ui.qml" PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
        qt_add_qml_module(${target} URI qml VERSION 1.0 RESOURCE_PREFIX "/" NO_PLUGIN NO_LINT NO_GENERATE_QMLTYPES
            QML_FILES ${QML_FILES})
        # Bytecode only, like QMLCACHE_FLAGS in a1edit.pro: the C++ the
        # compiler can also emit triples the build time for little gain.
        set_target_properties(${target} PROPERTIES QT_QMLCACHEGEN_ARGUMENTS "--only-bytecode")
        qt_add_resources(${target} ${target}_assets PREFIX "/" BASE "${SRC}" FILES ${DATA_FILES})
    else()
        qt_add_resources(${target} ${target}_assets PREFIX "/" BASE "${SRC}"
            FILES ${DATA_FILES} "${CMAKE_CURRENT_BINARY_DIR}/qmldir")
        # Compiled QML assigns basename aliases. Keep the test resources
        # alongside their qmldir even when Qt uses those aliases.
        qt_add_resources(${target} ${target}_qml_sources PREFIX "/qml" BASE "${SRC}/qml" FILES ${QML_FILES})
    endif()
    # The README, as F1's help when offline (:/help/README.md).
    qt_add_resources(${target} ${target}_help PREFIX "/help" BASE "${CMAKE_CURRENT_SOURCE_DIR}"
        FILES "${CMAKE_CURRENT_SOURCE_DIR}/README.md")
    # The same qsb step as qmake: SPIR-V plus GLSL, HLSL and MSL, served
    # at :/shaders/<name>.qsb. PRECOMPILE (Windows only) stores Direct3D
    # bytecode made by fxc at build time: left as HLSL source, the shaders
    # are compiled by D3DCompile when first drawn, which for these large
    # shaders takes minutes and freezes the monitor (or stalls an export).
    qt_add_shaders(${target} ${target}_shaders PREFIX "/" BASE "${SRC}" PRECOMPILE
        GLSL "100 es,120,150,300 es,330" HLSL 50 MSL 12 FILES ${SHADER_FILES})
endfunction()

# ---- The app ---------------------------------------------------------------------
qt_add_executable(a1edit WIN32 MACOSX_BUNDLE "${SRC}/main.cpp")
target_link_libraries(a1edit PRIVATE a1edit_core)
target_compile_definitions(a1edit PRIVATE A1EDIT_VERSION="${A1EDIT_VERSION}")
a1edit_add_resources(a1edit COMPILED_QML)
set_target_properties(a1edit PROPERTIES
    OUTPUT_NAME a1edit
    MACOSX_BUNDLE_BUNDLE_NAME "A1Edit"
    MACOSX_BUNDLE_GUI_IDENTIFIER "io.github.a1edit"
    # The whole version (0.0.3-beta): Sparkle compares it with the feed's
    # and shows it ("you have 0.0.3-beta").
    MACOSX_BUNDLE_BUNDLE_VERSION "${A1EDIT_VERSION}"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${A1EDIT_VERSION}"
    # bin/package-macos.sh copies src/icon.icns (bin/make-icns) here.
    MACOSX_BUNDLE_ICON_FILE a1edit.icns
    # Ours adds the microphone's usage description for voice-overs.
    MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/assets/Info.plist.in")
if(APPLE AND EXISTS "${CMAKE_CURRENT_BINARY_DIR}/a1edit.icns")
    target_sources(a1edit PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/a1edit.icns")
    set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/a1edit.icns" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
endif()
# Signed after each build with a real identity when the machine has one:
# the linker's ad-hoc signature changes with every build, and macOS keys
# privacy grants (the microphone, for voice-overs) to the signature, so it
# asked again after each rebuild. A1EDIT_CODESIGN_IDENTITY picks one ("-"
# keeps ad-hoc); left empty, the first code-signing identity in the
# keychain is used. CI has none and stays ad-hoc; bin/package-macos.sh
# signs packages itself.
if(APPLE)
    set(A1EDIT_CODESIGN_IDENTITY "" CACHE STRING "Code-signing identity for the app bundle after each build (\"-\" for ad-hoc)")
    set(_a1edit_identity "${A1EDIT_CODESIGN_IDENTITY}")
    if(_a1edit_identity STREQUAL "" AND NOT DEFINED ENV{CI})
        execute_process(COMMAND security find-identity -v -p codesigning
                        OUTPUT_VARIABLE _a1edit_identities ERROR_QUIET RESULT_VARIABLE _a1edit_security)
        if(_a1edit_security EQUAL 0 AND _a1edit_identities MATCHES "\\) ([0-9A-F]+) \"")
            set(_a1edit_identity "${CMAKE_MATCH_1}")
        endif()
    endif()
    if(NOT _a1edit_identity STREQUAL "" AND NOT _a1edit_identity STREQUAL "-")
        message(STATUS "A1Edit: signing the app bundle with ${_a1edit_identity}")
        add_custom_command(TARGET a1edit POST_BUILD
            COMMAND codesign --force --deep --identifier io.github.a1edit --sign "${_a1edit_identity}" "$<TARGET_BUNDLE_DIR:a1edit>"
            VERBATIM)
    endif()
endif()
if(WIN32 AND EXISTS "${CMAKE_CURRENT_BINARY_DIR}/a1edit.ico")
    file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/a1edit.rc"
         CONTENT "IDI_ICON1 ICON \"${CMAKE_CURRENT_BINARY_DIR}/a1edit.ico\"\n")
    target_sources(a1edit PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/a1edit.rc")
endif()

install(TARGETS a1edit BUNDLE DESTINATION . RUNTIME DESTINATION bin)
install(FILES LICENSE THIRD-PARTY-NOTICES.md DESTINATION share/doc/a1edit)
install(DIRECTORY licenses DESTINATION share/doc/a1edit)
if(UNIX AND NOT APPLE)
    install(FILES "${SRC}/icon.svg" DESTINATION share/icons/hicolor/scalable/apps RENAME a1edit.svg)
    install(FILES pkgbuild/a1edit.desktop DESTINATION share/applications)
    install(FILES pkgbuild/a1edit-mime.xml DESTINATION share/mime/packages RENAME a1edit.xml)
    install(FILES pkgbuild/a1edit-project.svg DESTINATION share/icons/hicolor/scalable/mimetypes
            RENAME application-x-a1edit-project.svg)
endif()

# Particles must draw the same bits as the old drawer kept in
# particles_reference.cpp, and the layer passes' four-pixels-at-a-time path
# the same bits as their one-pixel path (layerfx::applyPlain). GCC fuses
# multiplies and adds into FMAs by default (-ffp-contract=fast) and fuses the
# two shapes of loop differently, so these are compiled without fusing.
if(NOT MSVC)
    set_source_files_properties("${SRC}/layerfx_particles.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/tests/particles_reference.cpp"
                                "${SRC}/fx_puppet.cpp"
                                PROPERTIES COMPILE_OPTIONS "-ffp-contract=off")
    # The software renderer's pixel loops (wideloop.h). Nothing in them reads
    # errno after a math call or traps on one; both promises keep the compiler
    # from doing several pixels at a time, and the results stay the same bits.
    set_source_files_properties("${SRC}/compositor.cpp" "${SRC}/hdrsoft.cpp" "${SRC}/videodecoder.cpp"
                                "${SRC}/fx_modern.cpp" "${SRC}/fx_stylize.cpp" "${SRC}/taprows.cpp"
                                PROPERTIES COMPILE_OPTIONS "-fno-math-errno;-fno-trapping-math")
    set_source_files_properties("${SRC}/layerfx.cpp"
                                PROPERTIES COMPILE_OPTIONS "-ffp-contract=off;-fno-math-errno;-fno-trapping-math")
endif()

# ---- Tests ----------------------------------------------------------------------
if(A1EDIT_TESTS)
    enable_testing()
    qt_add_executable(a1edit_tests "${CMAKE_CURRENT_SOURCE_DIR}/tests/a1edit_tests.cpp"
                                 "${CMAKE_CURRENT_SOURCE_DIR}/tests/particles_reference.cpp")
    target_link_libraries(a1edit_tests PRIVATE a1edit_core Qt6::Test)
    add_library(vst3_fixture MODULE tests/vst3fixture.cpp)
    target_include_directories(vst3_fixture PRIVATE "${SRC}")
    add_dependencies(a1edit_tests vst3_fixture)
    target_compile_definitions(a1edit_tests PRIVATE VST3_FIXTURE_PATH="$<TARGET_FILE:vst3_fixture>")
    if(MSVC)
        # One very large test file: more sections than an object holds.
        target_compile_options(a1edit_tests PRIVATE /bigobj)
    endif()
    a1edit_add_resources(a1edit_tests)
    add_test(NAME a1edit_tests COMMAND a1edit_tests)
    # No display on CI machines; the tests render on the CPU anyway.
    # Never check for updates during test runs even when A1EDIT_UPDATES=ON.
    set_tests_properties(a1edit_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;A1EDIT_NO_UPDATES=1")
endif()
