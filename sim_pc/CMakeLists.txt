cmake_minimum_required(VERSION 3.22)
project(StickerTV_S31_PC_Sim C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

find_package(Python3 REQUIRED COMPONENTS Interpreter)

# Option to point to an already-extracted SDL2-devel-*-VC or SDL2-devel-*-mingw directory if offline
set(SDL2_PREBUILT_DIR "" CACHE PATH "Optional path to extracted SDL2-devel directory")

if(MSVC)
    if(NOT SDL2_PREBUILT_DIR)
        include(FetchContent)
        FetchContent_Declare(
            sdl2_vc
            URL https://github.com/libsdl-org/SDL/releases/download/release-2.30.11/SDL2-devel-2.30.11-VC.zip
            DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        )
        FetchContent_MakeAvailable(sdl2_vc)
        set(SDL2_ROOT_DIR "${sdl2_vc_SOURCE_DIR}")
    else()
        set(SDL2_ROOT_DIR "${SDL2_PREBUILT_DIR}")
    endif()
    set(SDL2_INCLUDE_DIR "${SDL2_ROOT_DIR}/include")
    set(SDL2_LIB "${SDL2_ROOT_DIR}/lib/x64/SDL2.lib")
    set(SDL2_DLL "${SDL2_ROOT_DIR}/lib/x64/SDL2.dll")
elseif(MINGW)
    if(NOT SDL2_PREBUILT_DIR)
        include(FetchContent)
        FetchContent_Declare(
            sdl2_mingw
            URL https://github.com/libsdl-org/SDL/releases/download/release-2.30.11/SDL2-devel-2.30.11-mingw.zip
            DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        )
        FetchContent_MakeAvailable(sdl2_mingw)
        set(SDL2_ROOT_DIR "${sdl2_mingw_SOURCE_DIR}")
    else()
        set(SDL2_ROOT_DIR "${SDL2_PREBUILT_DIR}")
    endif()
    set(SDL2_INCLUDE_DIR "${SDL2_ROOT_DIR}/x86_64-w64-mingw32/include/SDL2")
    set(SDL2_LIB "${SDL2_ROOT_DIR}/x86_64-w64-mingw32/lib/libSDL2.dll.a")
    set(SDL2_DLL "${SDL2_ROOT_DIR}/x86_64-w64-mingw32/bin/SDL2.dll")
else()
    find_package(SDL2 REQUIRED)
    set(SDL2_INCLUDE_DIR "${SDL2_INCLUDE_DIRS}")
    set(SDL2_LIB "${SDL2_LIBRARIES}")
endif()

set(REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/..")
set(GEN_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
file(MAKE_DIRECTORY "${GEN_DIR}")

# Generate C arrays for firmware EMBED_FILES assets
set(ASSET_SRCS "")
macro(add_bin_asset INPUT_FILE SYM_NAME)
    set(_out_c "${GEN_DIR}/${SYM_NAME}.c")
    add_custom_command(
        OUTPUT "${_out_c}"
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/bin2c.py"
                "${INPUT_FILE}" "${_out_c}" "${SYM_NAME}"
        DEPENDS "${INPUT_FILE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/bin2c.py"
        COMMENT "Embedding asset ${SYM_NAME}"
    )
    list(APPEND ASSET_SRCS "${_out_c}")
endmacro()

add_bin_asset("${REPO_ROOT}/components/ui_engine/assets/fallback_font_12.bin" "fallback_font_12_bin")
add_bin_asset("${REPO_ROOT}/components/ui_engine/assets/fallback_font_16.bin" "fallback_font_16_bin")
add_bin_asset("${REPO_ROOT}/components/sticker_core/assets/fallback_sticker.stv" "fallback_sticker_stv")

set(SDCARD_SIM_DIR "${CMAKE_CURRENT_SOURCE_DIR}/sdcard")
file(MAKE_DIRECTORY "${SDCARD_SIM_DIR}")

add_executable(stickertv_sim
    src/sim_main.c
    src/sim_disp_drv.c
    src/sim_bsp.c
    src/sim_lan_portal.c
    idf_shim/idf_shim.c
    third_party/cjson/cJSON.c
    "${REPO_ROOT}/components/ui_engine/src/gfx_2d.c"
    "${REPO_ROOT}/components/ui_engine/src/pixel_font.c"
    "${REPO_ROOT}/components/ui_engine/src/scene_mgr.c"
    "${REPO_ROOT}/components/sticker_core/src/sticker_core.c"
    "${REPO_ROOT}/components/apps/src/app_home_clock.c"
    "${REPO_ROOT}/components/apps/src/app_selftest.c"
    "${REPO_ROOT}/components/apps/src/app_web_portal.c"
    ${ASSET_SRCS}
)

target_include_directories(stickertv_sim PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/idf_shim"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/cjson"
    "${REPO_ROOT}/components/bsp/include"
    "${REPO_ROOT}/components/audio_engine/include"
    "${REPO_ROOT}/components/lan_portal/include"
    "${REPO_ROOT}/components/sticker_core/include"
    "${REPO_ROOT}/components/ui_engine/include"
    "${REPO_ROOT}/components/apps/include"
    "${SDL2_INCLUDE_DIR}"
)

target_compile_definitions(stickertv_sim PRIVATE
    BSP_SDCARD_MOUNT_POINT="${SDCARD_SIM_DIR}"
    SIM_NVS_PATH="${CMAKE_CURRENT_BINARY_DIR}/sim_nvs.json"
    _CRT_SECURE_NO_WARNINGS
)

if(MSVC)
    target_compile_options(stickertv_sim PRIVATE /utf-8 /W3)
else()
    target_compile_options(stickertv_sim PRIVATE -Wall -Wextra -finput-charset=UTF-8 -fexec-charset=UTF-8)
endif()

target_link_libraries(stickertv_sim PRIVATE "${SDL2_LIB}")

if(WIN32 AND SDL2_DLL)
    add_custom_command(TARGET stickertv_sim POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${SDL2_DLL}" "$<TARGET_FILE_DIR:stickertv_sim>/SDL2.dll"
        COMMENT "Copying SDL2.dll alongside stickertv_sim.exe"
    )
endif()
