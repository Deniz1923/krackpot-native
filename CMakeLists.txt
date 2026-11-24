cmake_minimum_required(VERSION 3.24)
project(krackpot_native LANGUAGES C CUDA)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CUDA_STANDARD 17)
set(CMAKE_CUDA_STANDARD_REQUIRED ON)

# RTX 40 series (Ada) is 89. Override with -DCMAKE_CUDA_ARCHITECTURES=<cc>.
set(CMAKE_CUDA_ARCHITECTURES "89" CACHE STRING "CUDA architectures")

find_package(CUDAToolkit REQUIRED)
option(KRACKPOT_SPECIALIZED_SQUARE "Experimental symmetric field squaring" OFF)
option(KRACKPOT_HASH_NOINLINE "Experimental separate hash function" OFF)
option(KRACKPOT_POINT_SHARED "Experimental paired-point coordinate sum and negative centre sharing" OFF)
option(KRACKPOT_SHA_NOINLINE "Experimental separate SHA device function" OFF)
option(KRACKPOT_RIPEMD_NOINLINE "Experimental separate RIPEMD device function" OFF)
option(KRACKPOT_INVERSE_NOINLINE "Experimental separate field inversion device function" OFF)
option(KRACKPOT_INVERSE_COMPACT "Experimental reuse of one field inversion slot" OFF)
option(KRACKPOT_MUL_COMPACT "Experimental compact multiplication loops" OFF)
option(KRACKPOT_MUL_COLUMN "Experimental column-wise full multiplication" OFF)
set(KRACKPOT_MUL_PTX "0" CACHE STRING "Experimental multiplication PTX: 0 off, 1 product carry, 2 row sweeps, 3 columns")
if(NOT KRACKPOT_MUL_PTX MATCHES "^[0123]$")
    message(FATAL_ERROR "KRACKPOT_MUL_PTX must be 0..3")
endif()
set(KRACKPOT_SQUARE_PTX "0" CACHE STRING "Experimental PTX symmetric squaring: 0 off, 1 auto, 2 noinline, 3 forceinline")
if(NOT KRACKPOT_SQUARE_PTX MATCHES "^[0123]$")
    message(FATAL_ERROR "KRACKPOT_SQUARE_PTX must be 0..3")
endif()
if(KRACKPOT_SQUARE_PTX GREATER 0 AND KRACKPOT_SPECIALIZED_SQUARE)
    message(FATAL_ERROR "KRACKPOT_SQUARE_PTX requires KRACKPOT_SPECIALIZED_SQUARE off")
endif()
if(KRACKPOT_MUL_PTX GREATER 0 AND (KRACKPOT_MUL_COLUMN OR KRACKPOT_MUL_COMPACT))
    message(FATAL_ERROR "PTX multiplication requires MUL_COLUMN and MUL_COMPACT off")
endif()
option(KRACKPOT_REDUCE_FUSED "Experimental fused first reduction fold" OFF)
option(KRACKPOT_ADD_PTX "Experimental PTX carry-chain field add/sub/neg" OFF)
option(KRACKPOT_REDUCE_COMPACT "Experimental compact PTX final reduction fold" OFF)
option(KRACKPOT_REDUCE_PTX "Experimental PTX fold-1 and fold-2 modular reduction" OFF)
option(KRACKPOT_LAZY_MOD "Experimental lazy [0, 2^256-1] intermediate modular reduction" OFF)
option(KRACKPOT_INV_SAFEGCD "Experimental 30-bit Bernstein-Yang safegcd field inverse" OFF)
set(KRACKPOT_REDUCE_SCHEDULE "0" CACHE STRING "Reduction schedule: 0 normal, 1 PTX carries, 2 fold during multiplication")
if(NOT KRACKPOT_REDUCE_SCHEDULE MATCHES "^[012]$" OR (KRACKPOT_REDUCE_SCHEDULE GREATER 0 AND NOT KRACKPOT_REDUCE_FUSED) OR (KRACKPOT_REDUCE_SCHEDULE STREQUAL "2" AND NOT KRACKPOT_MUL_PTX STREQUAL "3"))
    message(FATAL_ERROR "New reduction schedules require REDUCE_FUSED; schedule 2 also requires MUL_PTX=3")
endif()
if(KRACKPOT_REDUCE_COMPACT AND (NOT KRACKPOT_REDUCE_FUSED OR NOT KRACKPOT_REDUCE_SCHEDULE STREQUAL "0"))
    message(FATAL_ERROR "KRACKPOT_REDUCE_COMPACT requires REDUCE_FUSED=ON and REDUCE_SCHEDULE=0")
endif()
if((KRACKPOT_REDUCE_PTX OR KRACKPOT_LAZY_MOD) AND (NOT KRACKPOT_REDUCE_FUSED OR NOT KRACKPOT_REDUCE_COMPACT OR NOT KRACKPOT_REDUCE_SCHEDULE STREQUAL "0"))
    message(FATAL_ERROR "KRACKPOT_REDUCE_PTX and KRACKPOT_LAZY_MOD require REDUCE_FUSED=ON, REDUCE_COMPACT=ON, and REDUCE_SCHEDULE=0")
endif()
set(KRACKPOT_SHA_VARIANT "0" CACHE STRING "SHA schedule: 0 expanded, 1 rolling, 2 rolling chunks")
set(KRACKPOT_SHA_SCHEDULE "0" CACHE STRING "Expanded SHA scheduling: 0 baseline, 1 pre-add constants, 2 PTX rounds, 3 constexpr folding")
set(KRACKPOT_RIPEMD_SCHEDULE "0" CACHE STRING "RIPEMD scheduling: 0 baseline, 1 prepare both lanes, 2 constexpr tables, 3 constexpr interleaved, 4 constexpr sequential lanes")
option(KRACKPOT_RIPEMD_EARLY "Experimental RIPEMD-160 out[2] early-exit target match" OFF)
option(KRACKPOT_PACK_PRMT "Experimental __byte_perm compressed pubkey packing" OFF)
set(KRACKPOT_HASH_FMA "0" CACHE STRING "Experimental FMA-pipe hash offload: 0 off, 1 shr+2-add, 2 all-add, 3 balanced rot, 4 heavy rot")
set(KRACKPOT_TABLE_PLACEMENT "0" CACHE STRING "Experimental table placement: 0 baseline, 1 restrict+hoist+ldg, 2 __constant__ tables")
option(KRACKPOT_FULL_BATCH_FAST "Experimental full-batch fast path with partial-tail fallback" OFF)
option(KRACKPOT_HASH_REG_ABI "Experimental register-ABI __noinline__ hash match" OFF)
option(KRACKPOT_WINDOWED_INIT "Experimental 4-bit windowed thread-point initialization" OFF)
if(NOT KRACKPOT_SHA_SCHEDULE MATCHES "^[0123]$" OR NOT KRACKPOT_RIPEMD_SCHEDULE MATCHES "^[01234]$" OR NOT KRACKPOT_HASH_FMA MATCHES "^[01234]$")
    message(FATAL_ERROR "Unsupported hash scheduling option")
endif()
if(NOT KRACKPOT_TABLE_PLACEMENT MATCHES "^[012]$")
    message(FATAL_ERROR "KRACKPOT_TABLE_PLACEMENT must be 0..2")
endif()
if(KRACKPOT_HASH_REG_ABI AND (NOT KRACKPOT_HASH_NOINLINE OR KRACKPOT_RIPEMD_EARLY))
    message(FATAL_ERROR "KRACKPOT_HASH_REG_ABI requires KRACKPOT_HASH_NOINLINE=ON and KRACKPOT_RIPEMD_EARLY=OFF")
endif()
if(KRACKPOT_SHA_SCHEDULE GREATER 0 AND NOT KRACKPOT_SHA_VARIANT STREQUAL "0")
    message(FATAL_ERROR "SHA scheduling experiments require expanded SHA_VARIANT=0")
endif()
if(KRACKPOT_RIPEMD_EARLY AND KRACKPOT_RIPEMD_SCHEDULE LESS 2)
    message(FATAL_ERROR "KRACKPOT_RIPEMD_EARLY requires KRACKPOT_RIPEMD_SCHEDULE >= 2")
endif()
set(KRACKPOT_RIPEMD_UNROLL "16" CACHE STRING "RIPEMD rounds unroll factor: 4 or 16")
set(KRACKPOT_BLOCK_SIZE "64" CACHE STRING "CUDA threads per block: 64 or 128")
if(NOT KRACKPOT_SHA_VARIANT MATCHES "^[012]$" OR NOT KRACKPOT_RIPEMD_UNROLL MATCHES "^(4|16)$" OR NOT KRACKPOT_BLOCK_SIZE MATCHES "^(64|128)$")
    message(FATAL_ERROR "Unsupported experimental hash or block configuration")
endif()
set(KRACKPOT_BATCH_HALF "128" CACHE STRING "Inversion batch half-size: 32,64,128,256")
set(KRACKPOT_BATCHES_PER_THREAD "2" CACHE STRING "Batches per thread: 2,4,8")
if(NOT KRACKPOT_BATCH_HALF MATCHES "^(32|64|128|256)$" OR NOT KRACKPOT_BATCHES_PER_THREAD MATCHES "^(2|4|8)$")
    message(FATAL_ERROR "Unsupported kernel batch geometry")
endif()
set(KRACKPOT_MAX_REGISTERS "64" CACHE STRING "CUDA register cap; 0 lets the compiler choose")
if(NOT KRACKPOT_MAX_REGISTERS MATCHES "^[0-9]+$" OR KRACKPOT_MAX_REGISTERS GREATER 255)
    message(FATAL_ERROR "KRACKPOT_MAX_REGISTERS must be 0..255")
endif()
option(KRACKPOT_SPLIT_KERNELS "Experimental split curve-generation and hashing CUDA kernels" OFF)
set(KRACKPOT_SPLIT_BUFFER_KEYS "33554432" CACHE STRING "Bounded split-kernel key buffer capacity (multiple of 32)")
set(KRACKPOT_HASH_BLOCK_SIZE "128" CACHE STRING "Split hash kernel threads per block: 64, 128, 256")
set(KRACKPOT_HASH_MAX_REGISTERS "64" CACHE STRING "Split hash kernel CUDA register cap; 0 lets the compiler choose")
set(KRACKPOT_HASH_KEYS_PER_THREAD "1" CACHE STRING "Split hash kernel keys per thread: 1, 2, 4, 8")
if(NOT KRACKPOT_SPLIT_BUFFER_KEYS MATCHES "^[0-9]+$" OR KRACKPOT_SPLIT_BUFFER_KEYS LESS 65792 OR KRACKPOT_SPLIT_BUFFER_KEYS GREATER 268435456)
    message(FATAL_ERROR "KRACKPOT_SPLIT_BUFFER_KEYS must be 65792..268435456")
endif()
math(EXPR KRACKPOT_SPLIT_BUFFER_MOD "${KRACKPOT_SPLIT_BUFFER_KEYS} % 32")
if(NOT KRACKPOT_SPLIT_BUFFER_MOD EQUAL 0)
    message(FATAL_ERROR "KRACKPOT_SPLIT_BUFFER_KEYS must be a multiple of 32")
endif()
math(EXPR KRACKPOT_MIN_SPLIT_BUFFER "${KRACKPOT_BLOCK_SIZE} * ${KRACKPOT_BATCHES_PER_THREAD} * (2 * ${KRACKPOT_BATCH_HALF} + 1)")
if(KRACKPOT_SPLIT_KERNELS AND KRACKPOT_SPLIT_BUFFER_KEYS LESS KRACKPOT_MIN_SPLIT_BUFFER)
    message(FATAL_ERROR "KRACKPOT_SPLIT_BUFFER_KEYS (${KRACKPOT_SPLIT_BUFFER_KEYS}) must cover at least one workgroup (${KRACKPOT_MIN_SPLIT_BUFFER} keys)")
endif()
if(NOT KRACKPOT_HASH_BLOCK_SIZE MATCHES "^(64|128|256)$" OR NOT KRACKPOT_HASH_KEYS_PER_THREAD MATCHES "^(1|2|4|8)$")
    message(FATAL_ERROR "Unsupported split hash kernel configuration")
endif()
if(NOT KRACKPOT_HASH_MAX_REGISTERS MATCHES "^[0-9]+$" OR KRACKPOT_HASH_MAX_REGISTERS GREATER 255)
    message(FATAL_ERROR "KRACKPOT_HASH_MAX_REGISTERS must be 0..255")
endif()

set(C_SOURCES
    src/main.c
    src/coordinator.c
    src/progress.c
    src/chunk_order.c
    src/schedule.c
    src/coverage.c
    src/secp256k1_cpu.c
    src/hash_cpu.c
    src/uint256_host.c
)

set(CUDA_SOURCES
    src/search_kernel.cu
)
if(KRACKPOT_SPLIT_KERNELS)
    list(APPEND CUDA_SOURCES src/hash_kernel.cu)
endif()

add_executable(krackpot_native ${C_SOURCES} ${CUDA_SOURCES})

target_include_directories(krackpot_native PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CUDAToolkit_INCLUDE_DIRS}
)
target_compile_definitions(krackpot_native PRIVATE BATCH_HALF=${KRACKPOT_BATCH_HALF} BATCHES_PER_THREAD=${KRACKPOT_BATCHES_PER_THREAD})
target_compile_definitions(krackpot_native PRIVATE KRACKPOT_SPECIALIZED_SQUARE=$<BOOL:${KRACKPOT_SPECIALIZED_SQUARE}>)
set(EXPERIMENT_DEFINITIONS
    KRACKPOT_SHA_VARIANT=${KRACKPOT_SHA_VARIANT}
    KRACKPOT_SHA_SCHEDULE=${KRACKPOT_SHA_SCHEDULE}
    KRACKPOT_RIPEMD_SCHEDULE=${KRACKPOT_RIPEMD_SCHEDULE}
    KRACKPOT_RIPEMD_EARLY=$<BOOL:${KRACKPOT_RIPEMD_EARLY}>
    KRACKPOT_PACK_PRMT=$<BOOL:${KRACKPOT_PACK_PRMT}>
    KRACKPOT_HASH_FMA=${KRACKPOT_HASH_FMA}
    KRACKPOT_TABLE_PLACEMENT=${KRACKPOT_TABLE_PLACEMENT}
    KRACKPOT_FULL_BATCH_FAST=$<BOOL:${KRACKPOT_FULL_BATCH_FAST}>
    KRACKPOT_HASH_REG_ABI=$<BOOL:${KRACKPOT_HASH_REG_ABI}>
    KRACKPOT_WINDOWED_INIT=$<BOOL:${KRACKPOT_WINDOWED_INIT}>
    KRACKPOT_RIPEMD_UNROLL=${KRACKPOT_RIPEMD_UNROLL}
    KRACKPOT_HASH_NOINLINE=$<BOOL:${KRACKPOT_HASH_NOINLINE}>
    KRACKPOT_POINT_SHARED=$<BOOL:${KRACKPOT_POINT_SHARED}>
    KRACKPOT_SHA_NOINLINE=$<BOOL:${KRACKPOT_SHA_NOINLINE}>
    KRACKPOT_RIPEMD_NOINLINE=$<BOOL:${KRACKPOT_RIPEMD_NOINLINE}>
    KRACKPOT_INVERSE_NOINLINE=$<BOOL:${KRACKPOT_INVERSE_NOINLINE}>
    KRACKPOT_INVERSE_COMPACT=$<BOOL:${KRACKPOT_INVERSE_COMPACT}>
    KRACKPOT_MUL_COMPACT=$<BOOL:${KRACKPOT_MUL_COMPACT}>
    KRACKPOT_MUL_COLUMN=$<BOOL:${KRACKPOT_MUL_COLUMN}>
    KRACKPOT_MUL_PTX=${KRACKPOT_MUL_PTX}
    KRACKPOT_SQUARE_PTX=${KRACKPOT_SQUARE_PTX}
    KRACKPOT_ADD_PTX=$<BOOL:${KRACKPOT_ADD_PTX}>
    KRACKPOT_REDUCE_FUSED=$<BOOL:${KRACKPOT_REDUCE_FUSED}>
    KRACKPOT_REDUCE_COMPACT=$<BOOL:${KRACKPOT_REDUCE_COMPACT}>
    KRACKPOT_REDUCE_PTX=$<BOOL:${KRACKPOT_REDUCE_PTX}>
    KRACKPOT_LAZY_MOD=$<BOOL:${KRACKPOT_LAZY_MOD}>
    KRACKPOT_INV_SAFEGCD=$<BOOL:${KRACKPOT_INV_SAFEGCD}>
    KRACKPOT_REDUCE_SCHEDULE=${KRACKPOT_REDUCE_SCHEDULE}
    KRACKPOT_SPLIT_KERNELS=$<BOOL:${KRACKPOT_SPLIT_KERNELS}>
    SPLIT_BUFFER_KEYS=${KRACKPOT_SPLIT_BUFFER_KEYS}u
    HASH_BLOCK_SIZE=${KRACKPOT_HASH_BLOCK_SIZE}
    HASH_KEYS_PER_THREAD=${KRACKPOT_HASH_KEYS_PER_THREAD}
    WORKGROUP_SIZE=${KRACKPOT_BLOCK_SIZE})
target_compile_definitions(krackpot_native PRIVATE ${EXPERIMENT_DEFINITIONS})

target_compile_options(krackpot_native PRIVATE
    $<$<COMPILE_LANGUAGE:C>:-O3>
    $<$<COMPILE_LANGUAGE:C>:-march=native>
    $<$<COMPILE_LANGUAGE:C>:-Wall>
    $<$<COMPILE_LANGUAGE:C>:-Wextra>
    $<$<COMPILE_LANGUAGE:CUDA>:-O3>
    $<$<COMPILE_LANGUAGE:CUDA>:--use_fast_math>
)

if(KRACKPOT_SPLIT_KERNELS)
    if(KRACKPOT_MAX_REGISTERS GREATER 0)
        set_source_files_properties(src/search_kernel.cu PROPERTIES COMPILE_OPTIONS "-maxrregcount=${KRACKPOT_MAX_REGISTERS}")
    endif()
    if(KRACKPOT_HASH_MAX_REGISTERS GREATER 0)
        set_source_files_properties(src/hash_kernel.cu PROPERTIES COMPILE_OPTIONS "-maxrregcount=${KRACKPOT_HASH_MAX_REGISTERS}")
    endif()
elseif(KRACKPOT_MAX_REGISTERS GREATER 0)
    target_compile_options(krackpot_native PRIVATE $<$<COMPILE_LANGUAGE:CUDA>:-maxrregcount=${KRACKPOT_MAX_REGISTERS}>)
endif()

target_link_libraries(krackpot_native PRIVATE CUDA::cudart)

set_target_properties(krackpot_native PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}
)

install(TARGETS krackpot_native DESTINATION bin)

include(CTest)
if(BUILD_TESTING)
    add_executable(test_field_gpu tests/test_field_gpu.cu)
    target_include_directories(test_field_gpu PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include ${CMAKE_CURRENT_SOURCE_DIR}/tests)
    target_compile_definitions(test_field_gpu PRIVATE ${EXPERIMENT_DEFINITIONS})
    target_compile_definitions(test_field_gpu PRIVATE KRACKPOT_SPECIALIZED_SQUARE=$<BOOL:${KRACKPOT_SPECIALIZED_SQUARE}>)
    target_compile_options(test_field_gpu PRIVATE $<$<COMPILE_LANGUAGE:CUDA>:-O3>)
    target_link_libraries(test_field_gpu PRIVATE CUDA::cudart)
    add_executable(test_square_gpu tests/test_square_gpu.cu)
    target_include_directories(test_square_gpu PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    target_compile_definitions(test_square_gpu PRIVATE KRACKPOT_SPECIALIZED_SQUARE=$<BOOL:${KRACKPOT_SPECIALIZED_SQUARE}>)
    target_compile_definitions(test_square_gpu PRIVATE ${EXPERIMENT_DEFINITIONS})
    target_compile_options(test_square_gpu PRIVATE $<$<COMPILE_LANGUAGE:CUDA>:-O3>)
    target_link_libraries(test_square_gpu PRIVATE CUDA::cudart)
    add_executable(test_hash_gpu tests/test_hash_gpu.cu)
    target_include_directories(test_hash_gpu PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    target_compile_definitions(test_hash_gpu PRIVATE ${EXPERIMENT_DEFINITIONS})
    target_compile_options(test_hash_gpu PRIVATE $<$<COMPILE_LANGUAGE:CUDA>:-O3>)
    if(KRACKPOT_MAX_REGISTERS GREATER 0)
        foreach(vector_target test_square_gpu test_hash_gpu test_field_gpu)
            target_compile_options(${vector_target} PRIVATE $<$<COMPILE_LANGUAGE:CUDA>:-maxrregcount=${KRACKPOT_MAX_REGISTERS}>)
        endforeach()
    endif()
    target_link_libraries(test_hash_gpu PRIVATE CUDA::cudart)
    add_executable(test_dispatch_bounds tests/test_dispatch_bounds.c)
    target_include_directories(test_dispatch_bounds PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    add_test(NAME dispatch_bounds COMMAND test_dispatch_bounds)
    add_executable(test_coverage tests/test_coverage.c src/coverage.c src/hash_cpu.c)
    target_include_directories(test_coverage PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    add_test(NAME coverage COMMAND test_coverage)
    set(PROGRESS_TEST_SOURCES src/progress.c src/chunk_order.c src/hash_cpu.c)
    add_executable(test_progress tests/test_progress.c ${PROGRESS_TEST_SOURCES})
    target_include_directories(test_progress PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    add_test(NAME progress COMMAND test_progress)
    add_executable(test_progress_import tests/test_progress_import.c ${PROGRESS_TEST_SOURCES})
    target_include_directories(test_progress_import PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    add_test(NAME progress_import COMMAND test_progress_import)
    add_executable(test_checkpoint_faults tests/test_checkpoint_faults.c src/chunk_order.c src/hash_cpu.c)
    target_include_directories(test_checkpoint_faults PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    add_test(NAME checkpoint_faults COMMAND test_checkpoint_faults)
    add_executable(test_coordinator_checkpoint tests/test_coordinator_checkpoint.c
        ${PROGRESS_TEST_SOURCES} src/schedule.c src/coverage.c src/secp256k1_cpu.c src/uint256_host.c)
    target_include_directories(test_coordinator_checkpoint PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tests/fake_cuda ${CMAKE_CURRENT_SOURCE_DIR}/include)
    add_test(NAME coordinator_checkpoint_cpu COMMAND test_coordinator_checkpoint)
    add_executable(test_coordinator_checkpoint128 tests/test_coordinator_checkpoint.c
        ${PROGRESS_TEST_SOURCES} src/schedule.c src/coverage.c src/secp256k1_cpu.c src/uint256_host.c)
    target_compile_definitions(test_coordinator_checkpoint128 PRIVATE WORKGROUP_SIZE=128)
    target_include_directories(test_coordinator_checkpoint128 PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tests/fake_cuda ${CMAKE_CURRENT_SOURCE_DIR}/include)
    add_test(NAME coordinator_checkpoint_cpu128 COMMAND test_coordinator_checkpoint128)
    add_executable(test_coordinator_checkpoint_split tests/test_coordinator_checkpoint.c
        ${PROGRESS_TEST_SOURCES} src/schedule.c src/coverage.c src/secp256k1_cpu.c src/uint256_host.c)
    target_compile_definitions(test_coordinator_checkpoint_split PRIVATE KRACKPOT_SPLIT_KERNELS=1 SPLIT_BUFFER_KEYS=262144u)
    target_include_directories(test_coordinator_checkpoint_split PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tests/fake_cuda ${CMAKE_CURRENT_SOURCE_DIR}/include)
    add_test(NAME coordinator_checkpoint_cpu_split COMMAND test_coordinator_checkpoint_split)
    add_executable(test_checkpoint_model tests/test_checkpoint_model.c src/schedule.c src/coverage.c ${PROGRESS_TEST_SOURCES})
    target_include_directories(test_checkpoint_model PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    add_test(NAME checkpoint_model COMMAND test_checkpoint_model)
    set_tests_properties(checkpoint_model PROPERTIES TIMEOUT 60)
    add_executable(test_shuffle tests/test_shuffle.c src/schedule.c src/coverage.c ${PROGRESS_TEST_SOURCES})
    target_include_directories(test_shuffle PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    add_test(NAME shuffle COMMAND test_shuffle)
    set_tests_properties(shuffle PROPERTIES TIMEOUT 30)
    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    add_test(NAME cli_plan COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_krackpot_cli.py $<TARGET_FILE:krackpot_native>)
    add_test(NAME pool_import COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_pool_import.py)
    add_test(NAME thermal_guard COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_thermal_tuning.py)
    add_test(NAME square_arithmetic COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_square.py)
    add_test(NAME field_arithmetic COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_field.py)
    add_test(NAME hash_variants COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_hash_variants.py)
    add_test(NAME optimization_suite COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_optimization_suite.py)
    add_test(NAME profile_tools COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_profile_tools.py)
    add_test(NAME profile_analysis COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_profile_analysis.py)
    add_test(NAME launch_tools COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_launch_tools.py $<TARGET_FILE:krackpot_native>)
endif()
