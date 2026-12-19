# Cross-compile for Windows x64 with Zig on Linux:
#   cmake -S . -B build/win -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/zig/windows-x64.cmake
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(CMAKE_C_COMPILER zig cc -target x86_64-windows-gnu)
set(CMAKE_CXX_COMPILER zig c++ -target x86_64-windows-gnu)
set(CMAKE_AR "${CMAKE_CURRENT_LIST_DIR}/zig-ar")
set(CMAKE_RANLIB "${CMAKE_CURRENT_LIST_DIR}/zig-ranlib")
set(CMAKE_RC_COMPILER "${CMAKE_CURRENT_LIST_DIR}/zig-rc")
set(DOUMA_ZIG_TOOLCHAIN ON CACHE INTERNAL "Zig cross toolchain is in use")
