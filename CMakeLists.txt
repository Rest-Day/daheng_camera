cmake_minimum_required(VERSION 3.16)
project(daheng_camera LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

find_package(OpenCV REQUIRED COMPONENTS core highgui imgproc)
find_package(yaml-cpp REQUIRED)
find_package(Threads REQUIRED)

# 大恒 SDK：头文件在仓库内，库由系统里的 Galaxy SDK 安装包提供
set(DAHENG_INC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/daheng/inc")
find_library(GXIAPI_LIBRARY NAMES gxiapi REQUIRED)

add_executable(daheng_camera
    src/main.cpp
    src/camera.cpp
)

target_include_directories(daheng_camera PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/include/daheng_camera
    ${DAHENG_INC_DIR}
)

target_link_libraries(daheng_camera PRIVATE
    ${GXIAPI_LIBRARY}
    ${OpenCV_LIBS}
    yaml-cpp
    Threads::Threads
)

# 让程序在 build 目录里运行也能找到 camera.yaml
configure_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/camera.yaml
    ${CMAKE_CURRENT_BINARY_DIR}/camera.yaml
    COPYONLY
)

install(TARGETS daheng_camera RUNTIME DESTINATION bin)
install(FILES camera.yaml DESTINATION bin)