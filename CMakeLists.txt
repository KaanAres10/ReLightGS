cmake_minimum_required(VERSION 3.24)
project(3dgs_cpp_root LANGUAGES C CXX)

include(FetchContent)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if (NOT WIN32)
    message(FATAL_ERROR "This local setup is trimmed for Windows only.")
endif()

find_package(Vulkan REQUIRED COMPONENTS glslangValidator)

FetchContent_Declare(
    glfw
    GIT_REPOSITORY https://github.com/glfw/glfw
    GIT_TAG 3.3.9
)

FetchContent_GetProperties(glfw)
if (NOT glfw_POPULATED)
    FetchContent_Populate(glfw)

    set(GLFW_INSTALL OFF CACHE INTERNAL "Create GLFW installation target")
    set(GLFW_BUILD_DOCS OFF CACHE INTERNAL "Build GLFW documentation")
    set(GLFW_BUILD_TESTS OFF CACHE INTERNAL "Build GLFW test programs")
    set(GLFW_BUILD_EXAMPLES OFF CACHE INTERNAL "Build GLFW examples")

    add_subdirectory(${glfw_SOURCE_DIR} ${glfw_BINARY_DIR})
endif()

set(GLM_ENABLE_CXX_20 ON CACHE INTERNAL "Enable experimental features")

FetchContent_Declare(
    glm
    GIT_REPOSITORY https://github.com/g-truc/glm
    GIT_TAG 1.0.0
)
FetchContent_MakeAvailable(glm)

FetchContent_Declare(libenvpp
    GIT_REPOSITORY https://github.com/ph3at/libenvpp.git
    GIT_TAG v1.0.0
)
FetchContent_MakeAvailable(libenvpp)

FetchContent_Declare(spdlog
    GIT_REPOSITORY https://github.com/gabime/spdlog.git
    GIT_TAG v1.13.0
)
FetchContent_GetProperties(spdlog)
if (NOT spdlog_POPULATED)
    FetchContent_Populate(spdlog)
    add_subdirectory(${spdlog_SOURCE_DIR} ${spdlog_BINARY_DIR})
endif()

FetchContent_Declare(imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG v1.90.3
)
FetchContent_MakeAvailable(imgui)

FetchContent_Declare(stb GIT_REPOSITORY https://github.com/nothings/stb GIT_TAG master)
FetchContent_MakeAvailable(stb)

if (MSVC)
    set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} /ENTRY:mainCRTStartup")
endif ()

if (CMAKE_BUILD_TYPE MATCHES Debug)
    add_compile_definitions(DEBUG)
else ()
    add_compile_definitions(NDEBUG)
endif ()

add_compile_definitions(
    VKGS_ENABLE_GLFW
    VULKAN_HPP_NO_SPACESHIP_OPERATOR
)

add_subdirectory(src)
add_subdirectory(apps)