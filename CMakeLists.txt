cmake_minimum_required(VERSION 3.24)
project(XPMiniPlayer VERSION 1.1.3 LANGUAGES CXX)

if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

option(XPPLAYER_BUILD_TESTS "Build XP Mini Player tests" ON)

function(xpplayer_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:/W4;/permissive-;/utf-8;/EHsc>")
    else()
        target_compile_options(${target} PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:-Wall;-Wextra;-Wpedantic>")
    endif()
endfunction()

add_library(xpplayer_core STATIC
    src/playlist/player_core.cpp
    src/storage/player_storage.cpp
)
target_include_directories(xpplayer_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_features(xpplayer_core PUBLIC cxx_std_20)
set_target_properties(xpplayer_core PROPERTIES CXX_EXTENSIONS OFF)
xpplayer_warnings(xpplayer_core)

if(WIN32)
    target_link_libraries(xpplayer_core PUBLIC ole32)
    enable_language(RC)
    include(FetchContent)
    set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
    set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(BUILD_BINDINGS ON CACHE BOOL "" FORCE)
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    set(WITH_ZLIB OFF CACHE BOOL "" FORCE)
    if(MSVC)
        set(ENABLE_STATIC_RUNTIME ON CACHE BOOL "" FORCE)
    endif()
    FetchContent_Declare(taglib
        GIT_REPOSITORY https://github.com/taglib/taglib.git
        GIT_TAG v2.3.2
        GIT_SHALLOW TRUE
        GIT_SUBMODULES_RECURSE TRUE
    )
    FetchContent_MakeAvailable(taglib)

    add_library(xpplayer_library STATIC
        src/library/artwork.cpp
        src/library/library_import.cpp
        src/library/metadata_reader.cpp
    )
    target_include_directories(xpplayer_library PRIVATE "${taglib_SOURCE_DIR}/bindings/c")
    target_compile_definitions(xpplayer_library PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(xpplayer_library PUBLIC xpplayer_core PRIVATE tag_c gdiplus)
    set_target_properties(xpplayer_library PROPERTIES CXX_EXTENSIONS OFF)
    xpplayer_warnings(xpplayer_library)

    add_executable(xp-mini-player WIN32
        src/main.cpp
        src/app/application.cpp
        src/audio/media_player.cpp
        src/audio/audio_visualizer.cpp
        src/platform/diagnostics.cpp
        src/ui/accessibility.cpp
        src/ui/file_dialogs.cpp
        src/ui/icon_atlas.cpp
        src/ui/player_window.cpp
        src/ui/renderer.cpp
        src/ui/app.rc
    )
    set_target_properties(xp-mini-player PROPERTIES OUTPUT_NAME "XP Mini Player" CXX_EXTENSIONS OFF)
    set_property(SOURCE src/ui/app.rc PROPERTY OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/ui/app.manifest")
    target_include_directories(xp-mini-player PRIVATE src/ui)
    target_compile_definitions(xp-mini-player PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN
        WINVER=0x0A00 _WIN32_WINNT=0x0A00)
    target_link_libraries(xp-mini-player PRIVATE
        xpplayer_library gdiplus gdi32 user32 dwmapi mmdevapi mf mfplat mfuuid oleaut32 oleacc shell32 shlwapi uuid msimg32
    )
    if(MSVC)
        target_link_options(xp-mini-player PRIVATE /MANIFEST:NO)
    elseif(MINGW)
        target_link_options(xp-mini-player PRIVATE -municode -static)
    endif()
    xpplayer_warnings(xp-mini-player)
    add_custom_command(TARGET xp-mini-player POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/assets"
            "$<TARGET_FILE_DIR:xp-mini-player>/assets"
        COMMENT "Copying player runtime assets"
    )
endif()

if(XPPLAYER_BUILD_TESTS)
    enable_testing()
    add_executable(xpplayer-core-tests tests/core_tests.cpp)
    target_link_libraries(xpplayer-core-tests PRIVATE xpplayer_core)
    set_target_properties(xpplayer-core-tests PROPERTIES CXX_EXTENSIONS OFF)
    if(MINGW)
        target_link_options(xpplayer-core-tests PRIVATE -static)
    endif()
    xpplayer_warnings(xpplayer-core-tests)
    foreach(case playlist shuffle playback settings serialization)
        add_test(NAME xpplayer-${case} COMMAND xpplayer-core-tests ${case})
    endforeach()
    if(WIN32)
        add_executable(xpplayer-library-tests tests/library_tests.cpp)
        target_link_libraries(xpplayer-library-tests PRIVATE xpplayer_library)
        set_target_properties(xpplayer-library-tests PROPERTIES CXX_EXTENSIONS OFF)
        if(MINGW)
            target_link_options(xpplayer-library-tests PRIVATE -static)
        endif()
        xpplayer_warnings(xpplayer-library-tests)
        add_test(NAME xpplayer-library COMMAND xpplayer-library-tests)
    endif()
endif()
