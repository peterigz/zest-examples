cmake_minimum_required(VERSION 3.14 FATAL_ERROR)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

project(ZestExamples)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)

if(MSVC)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
endif()

# Point ZEST_DIR at a local Zest checkout during active library development, or use the submodule by default
set(ZEST_DIR "${CMAKE_CURRENT_SOURCE_DIR}/submodules/zest" CACHE PATH "Path to the Zest library checkout")
if(NOT EXISTS "${ZEST_DIR}/CMakeLists.txt")
    message(FATAL_ERROR "Zest not found at ${ZEST_DIR}. Run 'git submodule update --init --recursive' or pass -DZEST_DIR=<path to Zest>.")
endif()

add_subdirectory("${ZEST_DIR}" "${CMAKE_BINARY_DIR}/zest")

# Populate Zest's backend variables in this directory scope for example targets and helper functions
include("${ZEST_DIR}/cmake/ZestSlang.cmake")
include("${ZEST_DIR}/cmake/ZestD3D12.cmake")
include("${ZEST_DIR}/cmake/ZestVulkan.cmake")
include("${ZEST_DIR}/cmake/ZestMetal.cmake")
include("${ZEST_DIR}/cmake/ZestSDL2.cmake")

function(buildExamples)
    foreach(EXAMPLE ${EXAMPLES})
        buildExample(${EXAMPLE})
    endforeach(EXAMPLE)
endfunction(buildExamples)

function(buildExtraExamples)
    foreach(EXAMPLE ${EXTRA_EXAMPLES})
        buildExample(${EXAMPLE})
    endforeach(EXAMPLE)
endfunction(buildExtraExamples)

add_subdirectory(submodules/freetype)
if(SDL2_FOUND)
    add_subdirectory(examples/SDL2)
endif()
