# Ultimate Spider-Man (Xbox) for Windows: the game's recompiled code with the SDK's Windows runtime (Direct3D 12, XAudio2, SDL3).
# Needs Clang and LLD (LLVM for Windows), CMake and Ninja, and YOUR default.xbe from the retail disc, copied to
# assets/retail/default.xbe (see README.md).
#   cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
#   cmake --build build
cmake_minimum_required(VERSION 3.20)
project(UltimateSpiderMan CXX C)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

include(sdk/cmake/XbeRecomp.cmake)
file(GLOB XBE_HOST_SOURCES CONFIGURE_DEPENDS src/*/*.cpp)
list(FILTER XBE_HOST_SOURCES EXCLUDE REGEX "/src/(game|retail)/")
# the test disc's default_final.xbe (repaired by tools/rebuild2.py), only when it is there
set(USM_TARGETS UltimateSpiderManRetail)
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/assets/default.xbe)
    add_xbe_image(UltimateSpiderMan default.xbe game.toml 128 game)
    list(APPEND USM_TARGETS UltimateSpiderMan)
endif()
# the retail disc's default.xbe (LTCG Direct3D: config/retail.toml [abi])
add_xbe_image(UltimateSpiderManRetail retail/default.xbe retail.toml 128 retail)
# the renderer uses SSE4.1 intrinsics; M_PI needs _USE_MATH_DEFINES with the Windows CRT
# -UNDEBUG: full logs (info and debug lines) while the port is brought up
foreach(t ${USM_TARGETS})
    target_compile_options(${t} PRIVATE -msse4.2 -UNDEBUG)
    target_compile_definitions(${t} PRIVATE _USE_MATH_DEFINES NOMINMAX)
endforeach()
# the program's icon (resource 1, asked for by main.cpp and splash.cpp): the user's own picture, only when it is there
set(USM_ICON ${CMAKE_CURRENT_SOURCE_DIR}/assets/icon/usm.ico)
if(EXISTS ${USM_ICON})
    enable_language(RC)
    file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/usm_icon.rc CONTENT "1 ICON \"${USM_ICON}\"\n")
    set_source_files_properties(${CMAKE_CURRENT_BINARY_DIR}/usm_icon.rc PROPERTIES OBJECT_DEPENDS ${USM_ICON})
    foreach(t ${USM_TARGETS})
        target_sources(${t} PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/usm_icon.rc)
    endforeach()
endif()
# counts the hardware methods the retail build pushes itself (LTCG inlines most Direct3D calls)
# target_compile_definitions(UltimateSpiderManRetail PRIVATE XBE_WALK_STATS)
# reads the commands it pushes itself as a push buffer (sdk/runtime/xdk/d3d8.cpp WalkMethod, a usm-recomp addition)
target_compile_definitions(UltimateSpiderManRetail PRIVATE XBE_PUSH_INTERPRET=1)
