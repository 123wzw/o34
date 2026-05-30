cmake_minimum_required(VERSION 3.18)
project(MetamaterialFEMSolver LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(USE_CUDA "Enable GPU acceleration with CUDA" OFF)
option(BUILD_TESTS "Build tests" OFF)

find_package(ZeroMQ QUIET)
if(NOT ZeroMQ_FOUND)
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(ZMQ QUIET libzmq)
    endif()
endif()

if(USE_CUDA)
    enable_language(CUDA)
    find_package(CUDA REQUIRED)
    find_package(CUDAToolkit REQUIRED)
    message(STATUS "CUDA found: ${CUDA_VERSION}")
    message(STATUS "CUDA Toolkit: ${CUDAToolkit_VERSION}")
endif()

include_directories(
    ${CMAKE_SOURCE_DIR}/include
    ${CMAKE_SOURCE_DIR}/thirdparty/nlohmann
)

set(SOURCES
    src/cpp/fem_solver.cpp
    src/cpp/vtk_writer.cpp
    src/cpp/zmq_server.cpp
)

set(HEADERS
    include/fem_solver.h
    include/vtk_writer.h
    include/zmq_server.h
)

add_library(metamaterial_fem STATIC ${SOURCES} ${HEADERS})

if(USE_CUDA)
    target_compile_definitions(metamaterial_fem PRIVATE USE_CUDA)
    target_link_libraries(metamaterial_fem PRIVATE
        CUDA::cudart
        CUDA::cusparse
        CUDA::cusolver
    )
    set_target_properties(metamaterial_fem PROPERTIES
        CUDA_SEPARABLE_COMPILATION ON
        CUDA_ARCHITECTURES "70;75;80;86;89"
    )
endif()

if(ZeroMQ_FOUND)
    target_link_libraries(metamaterial_fem PRIVATE libzmq)
elseif(ZMQ_FOUND)
    target_include_directories(metamaterial_fem PRIVATE ${ZMQ_INCLUDE_DIRS})
    target_link_libraries(metamaterial_fem PRIVATE ${ZMQ_LIBRARIES})
else()
    message(FATAL_ERROR "ZeroMQ not found. Please install libzmq3-dev or equivalent.")
endif()

target_link_libraries(metamaterial_fem PRIVATE pthread)

add_executable(fem_solver_server src/cpp/main.cpp)
target_link_libraries(fem_solver_server PRIVATE metamaterial_fem)

if(USE_CUDA)
    target_compile_definitions(fem_solver_server PRIVATE USE_CUDA)
endif()

set_target_properties(fem_solver_server PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin
)

if(BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

install(TARGETS fem_solver_server
    RUNTIME DESTINATION bin
    LIBRARY DESTINATION lib
    ARCHIVE DESTINATION lib
)

install(DIRECTORY include/ DESTINATION include)

message(STATUS "========================================")
message(STATUS "  Metamaterial FEM Solver Configuration")
message(STATUS "========================================")
message(STATUS "  CUDA Acceleration: ${USE_CUDA}")
message(STATUS "  Build Tests: ${BUILD_TESTS}")
message(STATUS "  C++ Standard: ${CMAKE_CXX_STANDARD}")
message(STATUS "========================================")
