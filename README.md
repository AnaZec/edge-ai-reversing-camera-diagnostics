# automotive-edge-ai-platform

# Prerequisites 
Ubuntu, a C++ compiler that supports C++17, and CMake 3.16 or newer. Verified with GCC 13.3 and CMake 3.28.3.

# Build and test
From the repo root (the directory containing CMakeLists.txt), configure and build the project:

```sh
cmake -S . -B build
cmake --build build
```

Run the application

```sh
./build/out
```

Run the smoke test and greeting unit test with CTest:

```sh
ctest --test-dir build --output-on-failure
```
