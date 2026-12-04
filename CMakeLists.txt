cmake_minimum_required(VERSION 3.16)
project(automotive_edge_ai_platform LANGUAGES CXX)
add_executable(out src/main.cpp src/greetings.cpp)
add_executable(greeting_test src/greetings.cpp tests/greeting_test.cpp)
target_include_directories(greeting_test PRIVATE src)
target_compile_features(out PRIVATE cxx_std_17)
target_compile_options(out PRIVATE -Wall -Wextra -Wpedantic)
enable_testing()
add_test(NAME smoke_test COMMAND out)
add_test(NAME greeting_test COMMAND greeting_test)
install(TARGETS out RUNTIME DESTINATION bin)

add_executable(frame_test tests/frame_test.cpp)
target_include_directories(frame_test PRIVATE src)
target_compile_features(frame_test PRIVATE cxx_std_17)
add_test(NAME frame_test COMMAND frame_test)

add_executable(inference_test tests/inference_test.cpp)
target_include_directories(inference_test PRIVATE src)
target_compile_features(inference_test PRIVATE cxx_std_17)
add_test(NAME inference_test COMMAND inference_test)

add_executable(image_source_test tests/image_source_test.cpp)
target_include_directories(image_source_test PRIVATE src)
target_compile_features(image_source_test PRIVATE cxx_std_17)
add_test(NAME image_source_test COMMAND image_source_test)

add_executable(diagnostics_test tests/diagnostics_test.cpp)
target_include_directories(diagnostics_test PRIVATE src)
target_compile_features(diagnostics_test PRIVATE cxx_std_17)
add_test(NAME diagnostics_test COMMAND diagnostics_test)

add_executable(recorded_image_source_test
    tests/recorded_image_source_test.cpp
    src/recorded_image_source.cpp
)
target_include_directories(recorded_image_source_test PRIVATE src)
target_compile_features(recorded_image_source_test PRIVATE cxx_std_17)
add_test(NAME recorded_image_source_test COMMAND recorded_image_source_test)

find_package(Threads REQUIRED)

add_executable(recorded_replay
    src/recorded_replay.cpp
    src/recorded_image_source.cpp
)
target_compile_features(recorded_replay PRIVATE cxx_std_17)
target_link_libraries(recorded_replay PRIVATE Threads::Threads)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_executable(v4l2_capture
        src/v4l2_capture.cpp
        src/v4l2_image_source.cpp
    )
    target_compile_features(v4l2_capture PRIVATE cxx_std_17)
    target_compile_options(v4l2_capture PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_executable(frame_pipeline_demo
    src/frame_pipeline_demo.cpp
    src/recorded_image_source.cpp
)
target_compile_features(frame_pipeline_demo PRIVATE cxx_std_17)
target_link_libraries(frame_pipeline_demo PRIVATE Threads::Threads)

add_executable(frame_pipeline_test tests/frame_pipeline_test.cpp)
target_include_directories(frame_pipeline_test PRIVATE src)
target_compile_features(frame_pipeline_test PRIVATE cxx_std_17)
target_link_libraries(frame_pipeline_test PRIVATE Threads::Threads)
add_test(NAME frame_pipeline_test COMMAND frame_pipeline_test)

add_executable(camera_health_preprocessing_test
    tests/camera_health_preprocessing_test.cpp
    src/camera_health_preprocessing.cpp
)
target_include_directories(camera_health_preprocessing_test PRIVATE src)
target_compile_features(camera_health_preprocessing_test PRIVATE cxx_std_17)
add_test(NAME camera_health_preprocessing_test COMMAND camera_health_preprocessing_test)

option(EDGE_AI_ENABLE_TFLITE "Build camera-health inference with TensorFlow Lite" OFF)

if(EDGE_AI_ENABLE_TFLITE)
    find_package(tensorflow-lite CONFIG REQUIRED)

    add_library(camera_health_inference STATIC
        src/camera_health_preprocessing.cpp
        src/camera_health_inference.cpp
    )
    target_include_directories(camera_health_inference PUBLIC src)
    target_compile_features(camera_health_inference PUBLIC cxx_std_17)
    target_link_libraries(camera_health_inference PUBLIC tensorflow-lite::tensorflow-lite)

    add_executable(camera_health_inference_check
        tools/camera_health_inference_check.cpp
        src/recorded_image_source.cpp
    )
        target_link_libraries(camera_health_inference_check PRIVATE camera_health_inference)

    add_executable(camera_health_benchmark tools/camera_health_benchmark.cpp)
    target_link_libraries(camera_health_benchmark PRIVATE camera_health_inference)
endif()

add_executable(camera_health_diagnostics_test
    tests/camera_health_diagnostics_test.cpp
    src/camera_health_diagnostics.cpp
)
target_include_directories(camera_health_diagnostics_test PRIVATE src)
target_compile_features(camera_health_diagnostics_test PRIVATE cxx_std_17)
add_test(NAME camera_health_diagnostics_test COMMAND camera_health_diagnostics_test)

if(CMAKE_SYSTEM_NAME MATCHES "^(Linux|Buildroot)$")
    add_executable(camera_health_can
        tools/camera_health_can_rx.cpp
        src/camera_health_diagnostics.cpp
    )
    target_include_directories(camera_health_can PRIVATE src)
    target_compile_features(camera_health_can PRIVATE cxx_std_17)
    target_compile_options(camera_health_can PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(TARGET camera_health_can)
    target_sources(camera_health_can PRIVATE src/camera_health_can.cpp)

    if(EDGE_AI_ENABLE_TFLITE)
        add_executable(camera_health_monitor
            tools/camera_health_monitor.cpp
            src/camera_health_can.cpp
            src/camera_health_diagnostics.cpp
            src/recorded_image_source.cpp
        )
        target_include_directories(camera_health_monitor PRIVATE src)
        target_compile_features(camera_health_monitor PRIVATE cxx_std_17)
        target_compile_options(camera_health_monitor PRIVATE -Wall -Wextra -Wpedantic)
        target_link_libraries(camera_health_monitor PRIVATE
            camera_health_inference Threads::Threads
        )
    endif()
endif()

if(TARGET camera_health_monitor)
    install(TARGETS camera_health_monitor RUNTIME DESTINATION bin)
endif()
