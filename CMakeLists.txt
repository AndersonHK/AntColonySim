cmake_minimum_required(VERSION 3.24)
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" antcolonysim_version)
string(STRIP "${antcolonysim_version}" antcolonysim_version)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION")
project(AntColonySim VERSION "${antcolonysim_version}" LANGUAGES CXX)

if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

include(CTest)
include(GNUInstallDirs)
if(NOT WIN32)
    find_package(Threads REQUIRED)
endif()

option(ANTCOLONYSIM_BUILD_HOST "Build the interactive platform host" ON)
option(ANTCOLONYSIM_BUILD_IMPORTER "Build the external data importer" ON)
set(ANTCOLONYSIM_TEST_DATA "" CACHE PATH "Prepared or original external asset directory for the full tests")
if(WIN32)
    option(ANTCOLONYSIM_USE_SDL_HOST "Build the SDL3 host in place of the native Windows host" OFF)
else()
    set(ANTCOLONYSIM_USE_SDL_HOST ON)
endif()

function(antcolonysim_compile target)
    target_compile_features(${target} PUBLIC cxx_std_20)
    set_target_properties(${target} PROPERTIES CXX_EXTENSIONS OFF)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /WX /permissive- /fp:strict /Zc:__cplusplus /utf-8)
        target_compile_options(${target} PRIVATE "$<$<CONFIG:Release>:/Zi>")
        target_compile_definitions(${target} PRIVATE UNICODE _UNICODE)
        get_target_property(target_type ${target} TYPE)
        if(target_type STREQUAL "EXECUTABLE")
            target_link_options(${target} PRIVATE
                "$<$<CONFIG:Release>:/DEBUG:FULL;/OPT:REF;/OPT:ICF>"
                "$<$<CONFIG:Release>:/PDBALTPATH:$<TARGET_PDB_FILE_NAME:${target}>>")
        endif()
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -ffp-contract=off)
    endif()
endfunction()

function(antcolonysim_vulkan target)
    set(shaders)
    foreach(pair IN ITEMS
            "IndexedComposite.comp|IndexedCompositeSpirv.inc"
            "IndexedDepth.vert|IndexedDepthVertexSpirv.inc"
            "IndexedDepth.frag|IndexedDepthFragmentSpirv.inc")
        string(REPLACE "|" ";" parts "${pair}")
        list(GET parts 0 source)
        list(GET parts 1 include)
        set(shader "${CMAKE_CURRENT_BINARY_DIR}/${include}")
        add_custom_command(OUTPUT "${shader}"
            COMMAND Vulkan::glslc --target-env=vulkan1.0 -Os -mfmt=c
                    -o "${shader}" "${CMAKE_CURRENT_SOURCE_DIR}/native/${source}"
            DEPENDS "native/${source}" native/IndexedPixels.glsl VERBATIM)
        list(APPEND shaders "${shader}")
    endforeach()
    target_sources(${target} PRIVATE native/VulkanPresenter.cpp ${shaders})
    target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
    target_link_libraries(${target} PRIVATE Vulkan::Headers)
endfunction()

if(WIN32)
    set(storage_source platform/win32/SaveFiles.cpp)
    set(platform_sources ${storage_source} platform/win32/UserDirectories.cpp)
elseif(APPLE OR UNIX)
    set(storage_source platform/posix/SaveFiles.cpp)
    set(platform_sources ${storage_source} platform/posix/UserDirectories.cpp)
else()
    message(FATAL_ERROR "AntColonySim supports Windows, macOS, and Linux host toolchains.")
endif()

if(WIN32 AND (ANTCOLONYSIM_BUILD_HOST OR ANTCOLONYSIM_BUILD_IMPORTER))
    enable_language(RC)
    find_package(Python3 3 REQUIRED COMPONENTS Interpreter)
    set(icon_dir "${CMAKE_CURRENT_BINARY_DIR}/icon")
    set(icon_resource "${icon_dir}/ColonyIcon.rc")
    add_custom_command(
        OUTPUT "${icon_resource}" "${icon_dir}/antcolonysim.ico" "${icon_dir}/antcolonysim.png"
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/build_icon.py"
                --output "${icon_dir}"
        COMMAND "${CMAKE_COMMAND}" -E copy
                "${CMAKE_CURRENT_SOURCE_DIR}/platform/win32/ColonyIcon.rc" "${icon_resource}"
        DEPENDS tools/build_icon.py branding/engine.ico platform/win32/ColonyIcon.rc
                platform/win32/ColonyIconId.h
        VERBATIM)
    add_custom_target(antcolonysim_icon_files DEPENDS "${icon_resource}")
    function(antcolonysim_icon target)
        add_dependencies(${target} antcolonysim_icon_files)
        target_sources(${target} PRIVATE "${icon_resource}")
        target_include_directories(${target} PRIVATE "${icon_dir}" platform/win32)
    endfunction()
endif()

# Foundation and native scene sources are ordinary library translation units.
# Entry points and OS-specific adapters are linked only by the host or its tests.
file(GLOB foundation_sources CONFIGURE_DEPENDS foundation/*.cpp)
file(GLOB scene_sources CONFIGURE_DEPENDS native/*.cpp)
list(FILTER scene_sources EXCLUDE REGEX "/(Audio|AudioCueQueue|BuildIdentity|GameAudio|SessionDialog|VulkanPresenter|WindowPresentation|WinMain)\\.cpp$")
set(audio_sources native/Audio.cpp native/AudioCueQueue.cpp native/GameAudio.cpp)

add_library(antcolonysim_core STATIC ${foundation_sources} ${scene_sources} ${platform_sources}
            platform/UserProfilePaths.cpp)
if(MSVC)
    target_include_directories(antcolonysim_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
else()
    # On case-insensitive filesystems, the root VERSION file can shadow libc++ <version>.
    target_compile_options(antcolonysim_core PUBLIC "-iquote${CMAKE_CURRENT_SOURCE_DIR}")
endif()
target_include_directories(antcolonysim_core PUBLIC foundation native)
antcolonysim_compile(antcolonysim_core)
if(WIN32)
    target_link_libraries(antcolonysim_core PUBLIC shell32 ole32 uuid)
else()
    target_link_libraries(antcolonysim_core PUBLIC Threads::Threads)
endif()

if(ANTCOLONYSIM_BUILD_HOST)
    add_library(antcolonysim_host_audio STATIC ${audio_sources})
    target_link_libraries(antcolonysim_host_audio PRIVATE antcolonysim_core)
    antcolonysim_compile(antcolonysim_host_audio)

    if(ANTCOLONYSIM_USE_SDL_HOST)
        find_package(SDL3 3.2 CONFIG REQUIRED)
        target_compile_definitions(antcolonysim_host_audio PRIVATE ANTCOLONYSIM_AUDIO_SDL=1)
        target_link_libraries(antcolonysim_host_audio PRIVATE SDL3::SDL3)
        add_executable(antcolonysim MACOSX_BUNDLE platform/sdl/Main.cpp)
        target_link_libraries(antcolonysim PRIVATE SDL3::SDL3)
        if(WIN32)
            target_link_libraries(antcolonysim PRIVATE user32)
        endif()
        if(WIN32 AND TARGET SDL3::SDL3-shared)
            add_custom_command(TARGET antcolonysim POST_BUILD
                COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                    "$<TARGET_FILE:SDL3::SDL3-shared>" "$<TARGET_FILE_DIR:antcolonysim>"
                VERBATIM)
            install(IMPORTED_RUNTIME_ARTIFACTS SDL3::SDL3-shared RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
        endif()
        set_target_properties(antcolonysim PROPERTIES MACOSX_BUNDLE_BUNDLE_NAME "AntColonySim"
                              MACOSX_BUNDLE_GUI_IDENTIFIER "org.antcolonysim.engine"
                              MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}")
        find_package(Vulkan REQUIRED COMPONENTS glslc)
        antcolonysim_vulkan(antcolonysim)
        target_sources(antcolonysim PRIVATE platform/sdl/VulkanSurface.cpp)
    else()
        find_package(Vulkan REQUIRED COMPONENTS glslc)
        add_executable(antcolonysim WIN32 native/WinMain.cpp native/SessionDialog.cpp
            native/WindowPresentation.cpp native/BuildIdentity.cpp platform/win32/VulkanSurface.cpp)
        antcolonysim_vulkan(antcolonysim)
        target_link_libraries(antcolonysim_host_audio PRIVATE xaudio2 ole32)
        target_link_libraries(antcolonysim PRIVATE user32 gdi32 bcrypt comctl32)
        if(MSVC)
            target_link_options(antcolonysim PRIVATE "/MANIFESTINPUT:${CMAKE_CURRENT_SOURCE_DIR}/native/AntColonySim.manifest")
        endif()
    endif()
    if(WIN32 OR APPLE)
        set_target_properties(antcolonysim PROPERTIES OUTPUT_NAME AntColonySim)
    else()
        set_target_properties(antcolonysim PROPERTIES OUTPUT_NAME antcolonysim)
    endif()
    if(WIN32)
        antcolonysim_icon(antcolonysim)
    endif()
    target_link_libraries(antcolonysim PRIVATE antcolonysim_core antcolonysim_host_audio)
    antcolonysim_compile(antcolonysim)
    install(TARGETS antcolonysim RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}" BUNDLE DESTINATION .)
endif()

if(ANTCOLONYSIM_BUILD_IMPORTER)
    add_executable(antcolonysim-import tools/import_data.cpp foundation/EditionProfile.cpp ${storage_source})
    antcolonysim_compile(antcolonysim-import)
    if(WIN32)
        set_target_properties(antcolonysim-import PROPERTIES WIN32_EXECUTABLE TRUE)
        antcolonysim_icon(antcolonysim-import)
        target_link_libraries(antcolonysim-import PRIVATE bcrypt user32 gdi32 ole32 shell32 uuid)
    elseif(NOT APPLE)
        find_package(OpenSSL REQUIRED COMPONENTS Crypto)
        target_link_libraries(antcolonysim-import PRIVATE OpenSSL::Crypto)
    endif()
    install(TARGETS antcolonysim-import RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
endif()

if(BUILD_TESTING)
    add_library(antcolonysim_offline_audio STATIC ${audio_sources})
    target_compile_definitions(antcolonysim_offline_audio PRIVATE ANTCOLONYSIM_AUDIO_OFFLINE=1)
    target_link_libraries(antcolonysim_offline_audio PRIVATE antcolonysim_core)
    antcolonysim_compile(antcolonysim_offline_audio)

    file(GLOB check_sources CONFIGURE_DEPENDS tests/*Check.cpp)
    if(WIN32)
        list(APPEND check_sources native/WindowPresentation.cpp)
    else()
        list(FILTER check_sources EXCLUDE REGEX "/(AudioSettings|Autosave|DosSimSave|WindowPresentation)Check\\.cpp$")
    endif()
    add_executable(AntColonySimCheck headless/Check.cpp ${check_sources})
    target_link_libraries(AntColonySimCheck PRIVATE antcolonysim_core antcolonysim_offline_audio)
    antcolonysim_compile(AntColonySimCheck)
    add_test(NAME antcolonysim-core COMMAND AntColonySimCheck --core-only)
    if(ANTCOLONYSIM_TEST_DATA)
        add_test(NAME antcolonysim-external-data COMMAND AntColonySimCheck "${ANTCOLONYSIM_TEST_DATA}")
    endif()
endif()
