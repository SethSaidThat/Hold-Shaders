#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#	define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#	define NOMINMAX
#endif
#define IMGUI_DEFINE_MATH_OPERATORS

#include "RE/Skyrim.h"
#include "REL/Relocation.h"
#include "REX/REX/Singleton.h"
#include "SKSE/SKSE.h"

#include <shlobj.h>

#include <spdlog/sinks/basic_file_sink.h>

#include <SimpleIni.h>

#define DLLEXPORT __declspec(dllexport)

using namespace std::literals;

namespace logger = SKSE::log;

#define OFFSET(se, ae) static_cast<std::ptrdiff_t>(REL::VariantOffset(se, ae, 0).offset())

#include "version.h"

namespace Version
{
	inline constexpr std::size_t MAJOR = VERSION_MAJOR;
	inline constexpr std::size_t MINOR = VERSION_MINOR;
	inline constexpr std::size_t PATCH = VERSION_REVISION;

	inline constexpr std::string_view NAME    = VERSION_STR;
	inline constexpr std::string_view PROJECT = VERSION_PRODUCTNAME_STR;
}

#include "FUCK_API.h"
