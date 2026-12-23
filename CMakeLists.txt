cmake_minimum_required(VERSION 3.10)
project(atlas200_pocket_buddy LANGUAGES C)

option(CROSS_COMPILE "Use Atlas200 aarch64 cross-compiler on x86 host" OFF)
if(CROSS_COMPILE AND NOT CMAKE_SYSTEM_PROCESSOR MATCHES "aarch")
    set(CMAKE_C_COMPILER "/opt/compiler/bin/aarch64-linux-gnu-gcc")
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

add_compile_options(-Wall -Wextra -Wpedantic)

include_directories(${CMAKE_CURRENT_SOURCE_DIR}/include)

set(CORE_SOURCES
    src/sensor_algo.c
    src/pet_core.c
    src/pet_ui.c
)

add_executable(pocket_buddy
    src/main.c
    src/pet_hal.c
    ${CORE_SOURCES}
)
target_link_libraries(pocket_buddy m pthread)

enable_testing()
add_executable(test_pet
    tests/test_pet.c
    src/pet_hal.c
    ${CORE_SOURCES}
)
target_link_libraries(test_pet m pthread)
add_test(NAME pet_unit_tests COMMAND test_pet)
