cmake_minimum_required(VERSION 3.21)

# the dependencies come from vcpkg (vcpkg.json, manifest mode): configure
# with the toolchain of vcpkg, or a preset of CMakePresets.json
#   cmake --preset linux        (VCPKG_ROOT set to the vcpkg folder)
# r4fly is the "viewer" feature of the manifest (SDL2): without it,
# -DVCPKG_MANIFEST_NO_DEFAULT_FEATURES=ON -DR4_BUILD_APPS=OFF
if(DEFINED R4_BUILD_APPS AND NOT R4_BUILD_APPS)
    set(VCPKG_MANIFEST_NO_DEFAULT_FEATURES ON CACHE BOOL "")
endif()

project(r4nkine VERSION 0.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# MinGW: the printf family of the C standard (%zu), not the one of msvcrt
if(MINGW)
    add_compile_definitions(__USE_MINGW_ANSI_STDIO=1)
endif()

option(R4_BUILD_APPS "Build r4fly (needs SDL2)" ON)
option(R4_BUILD_EXAMPLES "Build the examples (with R4_BUILD_APPS)" ON)
option(R4_BUILD_TESTS "Build the tests" ON)
option(R4_WITH_ASSIMP "Read the other model formats with Assimp (FBX, COLLADA, 3DS, LWO, PLY, STL...)" ON)
option(R4_BUILD_XR "Build r4nkine_xr, virtual reality with OpenXR (the xr feature of the manifest)" ON)
option(R4_BUILD_AUDIO "Build r4nkine_audio, sound in space with OpenAL Soft (the audio feature of the manifest)" ON)
option(R4_BUILD_MAC_APP "Build R4fly.app: r4fly with the Quick Look preview of the models (macOS, with R4_BUILD_APPS)" OFF)

# the library: the GL functions are loaded at run time; glm (the math), stb
# (the images) and cgltf (glTF) are header-only libraries of vcpkg
find_package(glm CONFIG QUIET)
find_package(Stb QUIET)
find_path(CGLTF_INCLUDE_DIR cgltf.h)
if(NOT glm_FOUND OR NOT Stb_FOUND OR NOT CGLTF_INCLUDE_DIR)
    message(FATAL_ERROR "glm, stb or cgltf not found: configure with vcpkg, e.g. "
                        "cmake --preset linux (VCPKG_ROOT set), or "
                        "-DCMAKE_TOOLCHAIN_FILE=<vcpkg>/scripts/buildsystems/vcpkg.cmake")
endif()

add_library(r4nkine
    src/core/math.cpp
    src/gpu/gl/gl_device.cpp
    src/assets/model.cpp
    src/assets/obj_loader.cpp
    src/assets/gobj_loader.cpp
    src/assets/yaodl_loader.cpp
    src/assets/flipbin_loader.cpp
    src/assets/pfb_loader.cpp
    src/assets/dwb_loader.cpp
    src/assets/gset_loader.cpp
    src/assets/sv_loader.cpp
    src/assets/iv_loader.cpp
    src/assets/hrc_loader.cpp
    src/assets/flt_loader.cpp
    src/assets/perfly_loader.cpp
    src/assets/image_stb.cpp
    src/assets/upscale.cpp
    src/assets/gltf_loader.cpp
    src/assets/assimp_loader.cpp
    src/assets/repair_3ds.cpp
    src/scene/node.cpp
    src/scene/isect.cpp
    src/scene/fixed_step.cpp
    src/render/renderer.cpp
    src/render/viewer.cpp
    src/render/camera_path.cpp
    src/ui/ui.cpp
    src/ui/font_data.cpp
    src/ui/controls.cpp
    src/raster/raster.cpp
    src/render/overlay.cpp
    src/render/postprocess.cpp
)
add_library(r4nkine::r4nkine ALIAS r4nkine)
target_include_directories(r4nkine PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>)
target_include_directories(r4nkine PRIVATE ${Stb_INCLUDE_DIR} ${CGLTF_INCLUDE_DIR})
# glm in the interface; its vectors at zero and matrices at the identity
target_link_libraries(r4nkine PUBLIC glm::glm)
target_compile_definitions(r4nkine PUBLIC GLM_FORCE_CTOR_INIT)
# Assimp, a vcpkg port (the feature "assimp" of the manifest); without it, loadModel reads only the formats of R4nkine
if(R4_WITH_ASSIMP)
    find_package(assimp CONFIG QUIET)
    if(assimp_FOUND)
        target_link_libraries(r4nkine PRIVATE assimp::assimp)
        target_compile_definitions(r4nkine PRIVATE R4_HAVE_ASSIMP)
        message(STATUS "r4nkine: Assimp ${assimp_VERSION} for the other model formats")
    else()
        message(STATUS "r4nkine: Assimp not found, the other model formats are not read (vcpkg feature assimp)")
    endif()
endif()
if(MSVC)
    target_compile_options(r4nkine PRIVATE /W4)
    # fopen and sscanf are the portable C functions: not the fopen_s of MSVC
    target_compile_definitions(r4nkine PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
    target_compile_options(r4nkine PRIVATE -Wall -Wextra)
endif()

# r4::xr in its own library: only the programs that show VR need the OpenXR loader
if(R4_BUILD_XR)
    find_package(OpenXR CONFIG QUIET)
endif()
if(R4_BUILD_XR AND OpenXR_FOUND)
    add_library(r4nkine_xr src/xr/xr_session.cpp src/xr/xr_viewer.cpp)
    add_library(r4nkine::r4nkine_xr ALIAS r4nkine_xr)
    target_link_libraries(r4nkine_xr PUBLIC r4nkine PRIVATE OpenXR::headers OpenXR::openxr_loader)
    if(WIN32)
        # wglGetCurrentContext, for the binding of the session
        target_link_libraries(r4nkine_xr PRIVATE opengl32)
    endif()
    if(MSVC)
        target_compile_options(r4nkine_xr PRIVATE /W4)
    else()
        target_compile_options(r4nkine_xr PRIVATE -Wall -Wextra)
    endif()
    install(TARGETS r4nkine_xr EXPORT r4nkineTargets ARCHIVE DESTINATION lib LIBRARY DESTINATION lib)
elseif(R4_BUILD_XR)
    message(STATUS "r4nkine: OpenXR not found, no VR (the xr feature of vcpkg.json)")
endif()

# r4nkine_audio: the sounds of a program, in the space of the graph (docs/AUDIO.md). OpenAL Soft is LGPL: a shared library.
if(R4_BUILD_AUDIO)
    find_package(OpenAL CONFIG QUIET)
endif()
if(R4_BUILD_AUDIO AND OpenAL_FOUND)
    find_package(Threads REQUIRED)
    add_library(r4nkine_audio src/audio/audio.cpp src/audio/wav.cpp)
    add_library(r4nkine::r4nkine_audio ALIAS r4nkine_audio)
    target_link_libraries(r4nkine_audio PUBLIC r4nkine PRIVATE OpenAL::OpenAL Threads::Threads)
    if(MSVC)
        target_compile_options(r4nkine_audio PRIVATE /W4)
        target_compile_definitions(r4nkine_audio PRIVATE _CRT_SECURE_NO_WARNINGS)
    else()
        target_compile_options(r4nkine_audio PRIVATE -Wall -Wextra)
    endif()
    install(TARGETS r4nkine_audio EXPORT r4nkineTargets ARCHIVE DESTINATION lib LIBRARY DESTINATION lib)
elseif(R4_BUILD_AUDIO)
    message(STATUS "r4nkine: OpenAL Soft not found, no r4nkine_audio (the audio feature of vcpkg.json)")
endif()

if(R4_BUILD_APPS)
    find_package(SDL2 CONFIG REQUIRED)
    add_executable(r4fly apps/r4fly/main.cpp apps/r4fly/load.cpp apps/r4fly/gui.cpp)
    if(APPLE)
        enable_language(OBJCXX)
        target_sources(r4fly PRIVATE apps/r4fly/open_mac.mm)
        set_source_files_properties(apps/r4fly/open_mac.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
        target_link_libraries(r4fly PRIVATE "-framework Cocoa" "-framework UniformTypeIdentifiers")
    endif()
    target_link_libraries(r4fly PRIVATE r4nkine
        $<TARGET_NAME_IF_EXISTS:SDL2::SDL2main>
        $<IF:$<TARGET_EXISTS:SDL2::SDL2>,SDL2::SDL2,SDL2::SDL2-static>)
    if(TARGET r4nkine_xr)
        target_link_libraries(r4fly PRIVATE r4nkine_xr)
        target_compile_definitions(r4fly PRIVATE R4FLY_XR)
    endif()
    if(TARGET r4nkine_audio)
        target_link_libraries(r4fly PRIVATE r4nkine_audio)
        target_compile_definitions(r4fly PRIVATE R4FLY_AUDIO)
    endif()
    # the examples of the README, built with the viewer (SDL2)
    if(R4_BUILD_EXAMPLES)
        foreach(example hello_model forest hierarchy ui_panel cockpit town pick drive)
            add_executable(${example} examples/${example}.cpp)
            target_link_libraries(${example} PRIVATE r4nkine
                $<TARGET_NAME_IF_EXISTS:SDL2::SDL2main>
                $<IF:$<TARGET_EXISTS:SDL2::SDL2>,SDL2::SDL2,SDL2::SDL2-static>)
            install(TARGETS ${example} RUNTIME DESTINATION bin)
        endforeach()
    endif()
    # the viewer and the DLLs it needs (SDL2 on Windows), side by side
    install(TARGETS r4fly RUNTIME DESTINATION bin)
    if(WIN32)
        install(FILES $<TARGET_RUNTIME_DLLS:r4fly> DESTINATION bin)
    endif()
endif()

if(R4_BUILD_MAC_APP AND R4_BUILD_APPS AND APPLE)
    add_subdirectory(apps/quicklook)
endif()

if(R4_BUILD_TESTS)
    enable_testing()
    add_executable(r4_tests tests/tests.cpp)
    target_link_libraries(r4_tests PRIVATE r4nkine)
    add_test(NAME r4_tests COMMAND r4_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/data)
    if(TARGET r4nkine_audio)
        add_executable(r4_audio_tests tests/audio_tests.cpp)
        target_link_libraries(r4_audio_tests PRIVATE r4nkine_audio)
        add_test(NAME r4_audio_tests COMMAND r4_audio_tests)
    endif()
endif()

install(TARGETS r4nkine EXPORT r4nkineTargets ARCHIVE DESTINATION lib LIBRARY DESTINATION lib)
install(DIRECTORY include/r4 DESTINATION include)
install(EXPORT r4nkineTargets NAMESPACE r4nkine:: DESTINATION lib/cmake/r4nkine)
