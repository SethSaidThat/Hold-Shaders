cmake_minimum_required(VERSION 3.25)

project(
	HoldWindows
	VERSION 1.1.2
	LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Windows NG for desktop Skyrim.
set(ENABLE_SKYRIM_SE ON CACHE BOOL "" FORCE)
set(ENABLE_SKYRIM_AE ON CACHE BOOL "" FORCE)
set(ENABLE_SKYRIM_VR OFF CACHE BOOL "" FORCE)
set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
# Render and cell hooks will need hand-written trampolines.
set(SKSE_SUPPORT_XBYAK ON CACHE BOOL "" FORCE)

option(SEAMLESS_LOCAL_RELEASE "Build the pinned library with preinstalled vcpkg dependencies without deployment or debug symbols" OFF)
add_subdirectory(extern/CommonLibSSE-NG EXCLUDE_FROM_ALL)
if(SEAMLESS_LOCAL_RELEASE)
    # Keep batch membership stable. These four sources must compile separately:
    # duplicated EMPTY and __ImageBase definitions, and the Win32 VK_NUMLOCK and min/max macros.
    set_target_properties(CommonLibSSE PROPERTIES UNITY_BUILD ON UNITY_BUILD_MODE GROUP)
    get_target_property(LOCAL_COMMON_SOURCES CommonLibSSE SOURCES)
    set(LOCAL_COMMON_INDEX 0)
    foreach(SOURCE IN LISTS LOCAL_COMMON_SOURCES)
        if(SOURCE MATCHES "[.]cpp$")
            math(EXPR BATCH "${LOCAL_COMMON_INDEX} / 24")
            math(EXPR LOCAL_COMMON_INDEX "${LOCAL_COMMON_INDEX} + 1")
            if(NOT SOURCE MATCHES "/(AutoPropSetFunction|BSWin32KeyboardDevice|Interfaces|Translation)[.]cpp$")
                cmake_path(ABSOLUTE_PATH SOURCE BASE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/extern/CommonLibSSE-NG" NORMALIZE)
                set_source_files_properties("${SOURCE}"
                    TARGET_DIRECTORY CommonLibSSE PROPERTIES UNITY_GROUP "${BATCH}")
            endif()
        endif()
    endforeach()
    target_compile_options(CommonLibSSE PRIVATE /bigobj /Zc:inline /Gw /utf-8)
endif()

file(GLOB_RECURSE SOURCES CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(FILTER SOURCES EXCLUDE REGEX "/src/(Bridge|UI)/")
set(PLUGIN_TARGET HoldWindows)
add_library(HoldWindows SHARED ${SOURCES})
target_compile_definitions(HoldWindows PRIVATE WINDOWS_ONLY=1)
target_link_libraries(HoldWindows PRIVATE d3d11 d3dcompiler)
find_package(nlohmann_json CONFIG REQUIRED)
target_link_libraries(
	${PLUGIN_TARGET} PRIVATE
	CommonLibSSE::CommonLibSSE
	nlohmann_json::nlohmann_json
	comctl32
)
target_compile_definitions(
	${PLUGIN_TARGET} PRIVATE
	PLUGIN_NAME="${PROJECT_NAME}"
	PLUGIN_VERSION_MAJOR=${PROJECT_VERSION_MAJOR}
	PLUGIN_VERSION_MINOR=${PROJECT_VERSION_MINOR}
	PLUGIN_VERSION_PATCH=${PROJECT_VERSION_PATCH}
	# Dependencies in the PCH pull in <windows.h>; without LEAN_AND_MEAN that drags in the old
	# unnecessary Windows APIs into the precompiled header.
	WIN32_LEAN_AND_MEAN
	NOMINMAX
)

target_include_directories(${PLUGIN_TARGET} PRIVATE src)
target_precompile_headers(${PLUGIN_TARGET} PRIVATE <unordered_set> src/PCH.h)

if(MSVC AND SEAMLESS_LOCAL_RELEASE)
    target_compile_options(${PLUGIN_TARGET} PRIVATE "/d1trimfile:${CMAKE_SOURCE_DIR}/" /W2 /permissive- /utf-8 /bigobj /Zm250 /Zi)
    target_link_options(${PLUGIN_TARGET} PRIVATE /INCREMENTAL:NO /OPT:REF /OPT:ICF /DEBUG:FULL /PDBALTPATH:${PLUGIN_TARGET}.pdb)
elseif(MSVC)
	# The DLL that ships names no folder of the machine it was built on: source files (asserts,
	# log lines) relative to the repository, the PDB by its file name.
	file(TO_NATIVE_PATH "${CMAKE_SOURCE_DIR}/" SOURCE_ROOT_NATIVE)
	target_compile_options(${PLUGIN_TARGET} PRIVATE /W4 /permissive- /utf-8 /Zi "/d1trimfile:${SOURCE_ROOT_NATIVE}")
	# A PDB next to the DLL turns Crash Logger stack traces into function names and line numbers.
	# Named outright: the Visual Studio generator escaped "%_PDB%" and the DLL asked for a PDB called
	# "%%%WindowsNG.pdb%%%", so neither trainwreck nor llvm-symbolizer found it.
	target_link_options(${PLUGIN_TARGET} PRIVATE /DEBUG:FULL /OPT:REF /OPT:ICF /PDBALTPATH:${PLUGIN_TARGET}.pdb)
endif()
