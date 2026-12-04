cmake_minimum_required(VERSION 3.16)
project(camera_health_smoke LANGUAGES CXX)

find_package(tensorflow-lite CONFIG REQUIRED)

add_executable(camera_health_smoke main.cpp)
target_compile_features(camera_health_smoke PRIVATE cxx_std_17)
target_compile_options(camera_health_smoke PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(camera_health_smoke PRIVATE tensorflow-lite::tensorflow-lite)
install(TARGETS camera_health_smoke RUNTIME DESTINATION bin)
