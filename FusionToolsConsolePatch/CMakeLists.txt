cmake_minimum_required(VERSION 3.21)
project(FusionToolsConsolePatch LANGUAGES CXX)

# Windows / MSVC (or clang-cl) only: produces an F4SE plugin DLL.
add_library(FusionToolsConsolePatch SHARED src/FusionToolsConsolePatch.cpp)
target_compile_features(FusionToolsConsolePatch PRIVATE cxx_std_20)
if(MSVC)
	# /EHa is not needed: the guarded calls use __try/__except in functions without C++ objects.
	target_compile_options(FusionToolsConsolePatch PRIVATE /W4 /permissive- /utf-8)
	set_property(TARGET FusionToolsConsolePatch PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()
target_link_libraries(FusionToolsConsolePatch PRIVATE kernel32 shell32)
