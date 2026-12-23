cmake_minimum_required(VERSION 3.16)
project(silentfleet_textsim CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  add_compile_options(-Wall -Wextra -Wno-unused-parameter -Wno-misleading-indentation)
  # sqrt/log never set errno here, so the compiler can use the CPU's sqrt instruction directly.
  # Results are bit-identical (IEEE sqrt is exact); unlike -ffast-math this changes no arithmetic.
  add_compile_options(-fno-math-errno)
endif()
find_package(Threads REQUIRED)

# The simulation core: no console, no rendering. This is the part an Unreal port reuses.
add_library(sfcore STATIC src/core/data.cpp src/core/world.cpp src/core/sim.cpp src/core/sensors.cpp src/core/ai.cpp src/core/scenario.cpp src/core/battle.cpp src/core/groups.cpp src/core/menu.cpp src/core/terrain.cpp)
target_include_directories(sfcore PUBLIC include)

# Report feed wording, shared by any view (text, 2D, 3D)
add_library(sfreport STATIC src/report/report.cpp src/report/table.cpp src/report/lines.cpp src/report/json.cpp src/report/remote.cpp)
target_link_libraries(sfreport PUBLIC sfcore)
target_include_directories(sfreport PUBLIC src/report)

# Text frontend
add_library(sfconsole STATIC src/cli/console.cpp)
target_link_libraries(sfconsole PUBLIC sfreport)
target_include_directories(sfconsole PUBLIC src/cli)

add_executable(silentfleet src/cli/main.cpp)
target_link_libraries(silentfleet PRIVATE sfconsole Threads::Threads)

enable_testing()
add_executable(counter_tests tests/counter_tests.cpp)
target_link_libraries(counter_tests PRIVATE sfconsole)
add_test(NAME counters COMMAND counter_tests ${CMAKE_SOURCE_DIR}/data)
add_executable(remote_tests tests/remote_tests.cpp)
target_link_libraries(remote_tests PRIVATE sfreport)
add_test(NAME remote_table COMMAND remote_tests ${CMAKE_SOURCE_DIR}/data)

# Example of a non-console view: JSON frames of one side's picture plus its report lines
add_executable(frame_dump examples/frame_dump.cpp)
target_link_libraries(frame_dump PRIVATE sfreport)

add_executable(arena tools/arena.cpp)
target_link_libraries(arena PRIVATE sfcore sfreport)

# the sim as a service (fleet-scale step 5): sf-service owns the battle, clients talk JSON lines over TCP (POSIX sockets)
if(UNIX)
add_library(sfnet STATIC src/service/net.cpp)
target_include_directories(sfnet PUBLIC src/service)
add_executable(sf-service src/service/service.cpp)
target_link_libraries(sf-service sfconsole sfnet)
add_executable(sf-client src/service/client.cpp)
target_link_libraries(sf-client sfreport sfnet)
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_FOUND)
add_test(NAME service COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/service_test.py ${CMAKE_BINARY_DIR} WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
endif()
endif()
