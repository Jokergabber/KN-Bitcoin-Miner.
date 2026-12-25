cmake_minimum_required(VERSION 3.21)
project(KNMiner VERSION 1.0.1 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Qt6 REQUIRED COMPONENTS Widgets Network)
find_package(OpenSSL REQUIRED)

# RandomX (Monero PoW, Etappe 14): official tevador/RandomX library,
# BSD-3-Clause, pinned to the version Monero itself ships (v1.2.3).
# Fetched at configure time; only the static library is built
# (EXCLUDE_FROM_ALL keeps its tests/benchmark out of the build).
include(FetchContent)
FetchContent_Declare(randomx
    GIT_REPOSITORY https://github.com/tevador/RandomX.git
    GIT_TAG v1.2.3
    GIT_SHALLOW TRUE)
FetchContent_GetProperties(randomx)
if(NOT randomx_POPULATED)
    FetchContent_Populate(randomx)
    add_subdirectory(${randomx_SOURCE_DIR} ${randomx_BINARY_DIR}
                     EXCLUDE_FROM_ALL)
endif()
# The RandomX target exports no include directory; consumers include
# <randomx.h> from its src/ folder.
target_include_directories(randomx PUBLIC ${randomx_SOURCE_DIR}/src)

add_library(knminer_core STATIC core.cpp)
target_link_libraries(knminer_core PUBLIC OpenSSL::Crypto)
target_include_directories(knminer_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")

if(WIN32)
    configure_file(KNMiner.rc.in ${CMAKE_CURRENT_BINARY_DIR}/KNMiner.rc @ONLY)
    set(KNMINER_VERSION_RC ${CMAKE_CURRENT_BINARY_DIR}/KNMiner.rc)
endif()
qt_add_executable(KNMiner WIN32 main.cpp ${KNMINER_VERSION_RC})
# OpenCL is loaded dynamically at runtime (gpu_opencl.h), never linked,
# so the app also starts without a GPU/OpenCL driver. Only dl is needed.
target_link_libraries(KNMiner PRIVATE knminer_core randomx Qt6::Widgets Qt6::Network ${CMAKE_DL_LIBS})

include(CTest)
if(BUILD_TESTING)
    add_executable(test_target test_target.cpp)
    target_link_libraries(test_target PRIVATE knminer_core)
    add_test(NAME share_target COMMAND test_target)

    add_executable(test_sha256d test_sha256d.cpp)
    target_link_libraries(test_sha256d PRIVATE knminer_core)
    add_test(NAME sha256d_and_nonce_order COMMAND test_sha256d)

    add_executable(test_mining_logic test_mining_logic.cpp)
    target_link_libraries(test_mining_logic PRIVATE knminer_core)
    add_test(NAME mining_logic COMMAND test_mining_logic)

    add_executable(test_app_logic test_app_logic.cpp)
    add_test(NAME app_logic COMMAND test_app_logic)

    add_executable(test_pool_logic test_pool_logic.cpp)
    add_test(NAME pool_logic COMMAND test_pool_logic)

    add_executable(test_hardware_logic test_hardware_logic.cpp)
    add_test(NAME hardware_logic COMMAND test_hardware_logic)

    add_executable(test_gpu_logic test_gpu_logic.cpp)
    target_link_libraries(test_gpu_logic PRIVATE knminer_core ${CMAKE_DL_LIBS})
    add_test(NAME gpu_logic COMMAND test_gpu_logic)

    add_executable(test_stats_logic test_stats_logic.cpp)
    add_test(NAME stats_logic COMMAND test_stats_logic)

    add_executable(test_qa_logic test_qa_logic.cpp)
    target_link_libraries(test_qa_logic PRIVATE knminer_core)
    add_test(NAME qa_logic COMMAND test_qa_logic)

    add_executable(test_stratum_mock test_stratum_mock.cpp)
    target_link_libraries(test_stratum_mock PRIVATE knminer_core)
    if(WIN32)
        target_link_libraries(test_stratum_mock PRIVATE ws2_32)
    endif()
    add_test(NAME stratum_mock COMMAND test_stratum_mock)

    add_executable(test_wallet_logic test_wallet_logic.cpp)
    target_link_libraries(test_wallet_logic PRIVATE knminer_core)
    add_test(NAME wallet_logic COMMAND test_wallet_logic)

    add_executable(test_thermal test_thermal.cpp)
    add_test(NAME thermal_guard COMMAND test_thermal)

    add_executable(test_lhm_logic test_lhm_logic.cpp)
    add_test(NAME lhm_logic COMMAND test_lhm_logic)

    add_executable(test_stratum_logic test_stratum_logic.cpp)
    target_link_libraries(test_stratum_logic PRIVATE knminer_core)
    add_test(NAME stratum_logic COMMAND test_stratum_logic)

    add_executable(test_monero_logic test_monero_logic.cpp)
    target_link_libraries(test_monero_logic PRIVATE knminer_core randomx)
    add_test(NAME monero_logic COMMAND test_monero_logic)

    add_executable(test_monero_mock test_monero_mock.cpp)
    target_link_libraries(test_monero_mock PRIVATE knminer_core randomx)
    if(WIN32)
        target_link_libraries(test_monero_mock PRIVATE ws2_32)
    endif()
    add_test(NAME monero_mock COMMAND test_monero_mock)

    add_executable(test_xelis_logic test_xelis_logic.cpp)
    target_link_libraries(test_xelis_logic PRIVATE knminer_core)
    add_test(NAME xelis_logic COMMAND test_xelis_logic)

    add_executable(test_xelis_mock test_xelis_mock.cpp)
    target_link_libraries(test_xelis_mock PRIVATE knminer_core)
    if(WIN32)
        target_link_libraries(test_xelis_mock PRIVATE ws2_32)
    endif()
    add_test(NAME xelis_mock COMMAND test_xelis_mock)
endif()
