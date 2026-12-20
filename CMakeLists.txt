# Mimimum CMake version
cmake_minimum_required(VERSION 3.24.0)

# =========================
# Project Configuration
# =========================
project(
	# Must match folder name
	FeetOfSkyrim
	DESCRIPTION "Inverse Kinematics - Feet of Skyrim"
	VERSION     1.0.0
	LANGUAGES   CXX
)

# =========================
# Metadata / Licensing
# =========================
set(PROJECT_AUTHOR  "TwistedModding")
set(PROJECT_YEAR    "2026")
set(PROJECT_LICENSE "")

# =========================
# CMake Module Path
# =========================
list(APPEND CMAKE_MODULE_PATH ${PROJECT_SOURCE_DIR}/cmake)

# =========================
# Project Modules
# =========================
include(utility_config)
include(project_config)

# =========================
# CommonLibSSE Variant
# =========================
set(COMMONLIB_VARIANT "vs2022-ng")
option(SKYRIM_SUPPORT_AE "Enables support for Skyrim AE" ON)
option(INSTALL_IMGUI "Installs imgui framework" ON)

# =========================
# Submodules / Dependencies
# =========================
include(submodule_config)
