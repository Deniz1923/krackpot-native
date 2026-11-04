# Kangaroo Fork for Puzzle 71 — CMake Build
# Mirrors krackpot-native CMakeLists.txt with CUDA arch default 89

cmake_minimum_required(VERSION 3.24)
project(kangaroo_native LANGUAGES CXX CUDA)

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CUDA_STANDARD 17)
set(CMAKE_CUDA_STANDARD_REQUIRED ON)

# Default CUDA architecture 89 (RTX 4070 / Ada)
set(CMAKE_CUDA_ARCHITECTURES "89" CACHE STRING "CUDA architectures")

find_package(CUDAToolkit REQUIRED)

# Include directories
include_directories(
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/../../include
    ${CUDAToolkit_INCLUDE_DIRS}
)

# Source groups
set(CPP_SOURCES
    Kangaroo.cpp
    main.cpp
    HashTable.cpp
    Timer.cpp
    Thread.cpp
    Check.cpp
    Backup.cpp
    Merge.cpp
    PartMerge.cpp
    SECPK1/Int.cpp
    SECPK1/IntMod.cpp
    SECPK1/IntGroup.cpp
    SECPK1/Point.cpp
    SECPK1/SECP256K1.cpp
    SECPK1/Random.cpp
)

# Network stub (always included, but stubbed in Task 2)
set(CPP_SOURCES ${CPP_SOURCES} Network.cpp)

set(CUDA_SOURCES
    GPU/GPUEngine.cu
    GPU/GPUCompute.cu
)

# Executable
add_executable(kangaroo_native ${CPP_SOURCES} ${CUDA_SOURCES})

target_compile_options(kangaroo_native PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:-O3>
    $<$<COMPILE_LANGUAGE:CXX>:-m64>
    $<$<COMPILE_LANGUAGE:CXX>:-mssse3>
    $<$<COMPILE_LANGUAGE:CXX>:-Wno-unused-result>
    $<$<COMPILE_LANGUAGE:CXX>:-Wno-write-strings>
    $<$<COMPILE_LANGUAGE:CXX>:-DWITHGPU>
    $<$<COMPILE_LANGUAGE:CUDA>:-O3>
    $<$<COMPILE_LANGUAGE:CUDA>:-maxrregcount=64>
    $<$<COMPILE_LANGUAGE:CUDA>:-use_fast_math>
)

target_link_libraries(kangaroo_native PRIVATE CUDA::cudart pthread)

set_target_properties(kangaroo_native PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
)
