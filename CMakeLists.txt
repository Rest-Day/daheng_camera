cmake_minimum_required(VERSION 3.16)
project(camera_collect LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if (NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "构建类型" FORCE)
endif()

# ---------------------------------------------------------------- 定位大恒 SDK
set(GALAXY_SDK_ROOT "" CACHE PATH "大恒 Galaxy SDK 根目录（含 APIDll / GenTL / GenICam）")

if (NOT GALAXY_SDK_ROOT AND DEFINED ENV{GALAXY_SDK_ROOT})
    set(GALAXY_SDK_ROOT "$ENV{GALAXY_SDK_ROOT}")
endif()

if (NOT GALAXY_SDK_ROOT AND WIN32)
    foreach(_cand "C:/Program Files/Daheng Imaging/GalaxySDK"
                  "C:/Program Files (x86)/Daheng Imaging/GalaxySDK")
        if (EXISTS "${_cand}/GenTL")
            set(GALAXY_SDK_ROOT "${_cand}")
            break()
        endif()
    endforeach()
endif()

if (NOT GALAXY_SDK_ROOT)
    message(WARNING "未找到大恒 Galaxy SDK；请用 -DGALAXY_SDK_ROOT=<SDK 根目录> 指定。")
endif()

# 头文件优先用本工程内含的兼容副本（scripts/prepare-sdk-headers.ps1 生成）
set(GALAXY_INC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/galaxy/inc")
if (NOT EXISTS "${GALAXY_INC_DIR}/GxIAPI.h")
    set(GALAXY_INC_DIR "${GALAXY_SDK_ROOT}/Development/VC SDK/inc")
    message(STATUS "使用 SDK 原始头文件: ${GALAXY_INC_DIR}")
else()
    message(STATUS "使用工程内头文件副本: ${GALAXY_INC_DIR}")
endif()

add_executable(camera_collect
    src/main.cpp
    src/config.cpp
    src/frame.cpp
    src/gx_camera.cpp
    src/sdk_env.cpp
    src/self_test.cpp
)

target_include_directories(camera_collect PRIVATE src "${GALAXY_INC_DIR}")

if (WIN32)
    if (CMAKE_SIZEOF_VOID_P EQUAL 8)
        set(_arch "x64")
        set(_api_dll_dir "${GALAXY_SDK_ROOT}/APIDll/Win64")
        set(_genicam_dll_dir "${GALAXY_SDK_ROOT}/GenICam/bin/Win64_x64")
    else()
        set(_arch "x86")
        set(_api_dll_dir "${GALAXY_SDK_ROOT}/APIDll/Win32")
        set(_genicam_dll_dir "${GALAXY_SDK_ROOT}/GenICam/bin/Win32_i86")
    endif()

    target_link_libraries(camera_collect PRIVATE
        "${GALAXY_SDK_ROOT}/Development/VC SDK/lib/${_arch}/GxIAPI.lib"
        advapi32
    )

    if (MINGW)
        # 目标机器不一定装 MinGW 运行时，静态链接省事
        target_link_options(camera_collect PRIVATE -static-libgcc -static-libstdc++)
    endif()

    # 运行时依赖：GxIAPI.dll + GenICam 全家桶，复制到输出目录
    foreach(_dir IN ITEMS "${_api_dll_dir}" "${_genicam_dll_dir}")
        if (EXISTS "${_dir}")
            file(GLOB _dlls "${_dir}/*.dll")
            foreach(_dll IN LISTS _dlls)
                add_custom_command(TARGET camera_collect POST_BUILD
                    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_dll}" "$<TARGET_FILE_DIR:camera_collect>"
                    COMMENT "复制运行时依赖 $(notdir ${_dll})")
            endforeach()
        endif()
    endforeach()
else()
    # Linux：apt 安装 Galaxy SDK 后一般可在默认搜索路径找到
    find_package(Threads REQUIRED)
    find_library(GXIAPI_LIBRARY NAMES gxiapi REQUIRED)
    target_link_libraries(camera_collect PRIVATE ${GXIAPI_LIBRARY} Threads::Threads)
endif()
