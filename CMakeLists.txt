cmake_minimum_required(VERSION 3.21)

project(
	PortalSpheres
	VERSION 1.0.1
	LANGUAGES CXX
)

# Layout follows SKSE_Template_HelloWorld (src/, CMakePresets.json, vcpkg manifest), with
# CommonLib consumed the way its maintained fork documents (extern/CommonLibSSE-NG/PREBUILT.md):
# add_subdirectory + add_commonlibsse_plugin.
#
# CommonLib: alandtse/CommonLibSSE-NG pinned at tag v12.1.0 (first-class support for
# runtime 1.7.104, see include/SKSE/Version.h). It declares cxx_std_23 as an INTERFACE
# requirement, so the PLUGIN compiles as C++23; the pure math (src/portal/math.h) and its
# test target are C++20.

option(PORTALSPHERES_BUILD_TESTS "Build the math unit tests" ON)
set(PORTALSPHERES_DEPLOY_DIR "" CACHE PATH "Optional: copy the built DLL + data here (e.g. an MO2 mod folder)")

# ---- CommonLibSSE-NG ---------------------------------------------------------------------
set(BUILD_TESTS OFF CACHE BOOL "CommonLib unit tests" FORCE)
# Built from source (the prebuilt bundle needs a newer MSVC than VS 2022 ships), flat only.
set(ENABLE_SKYRIM_SE ON CACHE BOOL "" FORCE)
set(ENABLE_SKYRIM_AE ON CACHE BOOL "" FORCE)
set(ENABLE_SKYRIM_VR OFF CACHE BOOL "" FORCE)
add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/extern/CommonLibSSE-NG" commonlib EXCLUDE_FROM_ALL)
include("${CMAKE_CURRENT_SOURCE_DIR}/extern/CommonLibSSE-NG/cmake/CommonLibSSE.cmake")  # only auto-included on the prebuilt path

# ---- The plugin --------------------------------------------------------------------------
add_commonlibsse_plugin(
	${PROJECT_NAME}
	NAME "PortalSpheres"
	AUTHOR "NiamosStyle"
	VERSION ${PROJECT_VERSION}
	SOURCES
		src/main.cpp
		src/Boots.cpp
		src/FallKills.cpp
		src/Focus.cpp
		src/Fx.cpp
		src/Ray.cpp
		src/Spot.cpp
		src/Ohniel.cpp
		src/PocketLedger.cpp
		src/Roleplay.cpp
		src/Ward.cpp
		src/Hooks.cpp
		src/HookOwner.cpp
		src/Portals.cpp
		src/Runes.cpp
		src/Rock.cpp
		src/Jail.cpp
		src/Pursuit.cpp
		src/Settings.cpp
		src/Menu.cpp
		src/View.cpp
)
find_package(minhook CONFIG REQUIRED)
target_link_libraries(${PROJECT_NAME} PRIVATE minhook::minhook d3d11 d3dcompiler dxgi)
target_include_directories(${PROJECT_NAME} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
# SKSE Menu Framework 3.18 API header (LGPL-2.1, header-only; resolves its DLL at runtime, so the
# plugin still loads without the framework). See extern/SKSEMenuFramework/SOURCE.txt.
target_include_directories(${PROJECT_NAME} SYSTEM PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/extern/SKSEMenuFramework")
target_compile_options(${PROJECT_NAME} PRIVATE /external:W0)
target_precompile_headers(${PROJECT_NAME} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/PCH.h")
target_compile_options(${PROJECT_NAME} PRIVATE /W4 /permissive- /utf-8 /Zc:preprocessor)
target_compile_definitions(${PROJECT_NAME} PRIVATE NOMINMAX)  # windows.h min/max macros break std::min/max

# ---- Math unit tests (no CommonLib) ------------------------------------------------------
if(PORTALSPHERES_BUILD_TESTS)
	enable_testing()
	add_executable(PortalSpheresMathTests tests/math_tests.cpp)
	target_include_directories(PortalSpheresMathTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
	target_compile_features(PortalSpheresMathTests PRIVATE cxx_std_20)
	set_target_properties(PortalSpheresMathTests PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
	target_compile_options(PortalSpheresMathTests PRIVATE /W4 /permissive- /utf-8)
	add_test(NAME math COMMAND PortalSpheresMathTests)
	# Reflection Ward maths (folded in from the ReflectionWard mod)
	add_executable(WardMathTests tests/ward_math_tests.cpp)
	target_include_directories(WardMathTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
	set_target_properties(WardMathTests PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
	target_compile_options(WardMathTests PRIVATE /W4 /permissive- /utf-8)
	add_test(NAME ward_math COMMAND WardMathTests)
endif()

# ---- Optional deploy (e.g. -DPORTALSPHERES_DEPLOY_DIR=".../ModOrganizer/.../mods/Portal Spheres") ----
if(PORTALSPHERES_DEPLOY_DIR)
	add_custom_command(
		TARGET ${PROJECT_NAME} POST_BUILD
		COMMAND "${CMAKE_COMMAND}" -E make_directory "${PORTALSPHERES_DEPLOY_DIR}/SKSE/Plugins"
		COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:${PROJECT_NAME}>" "${PORTALSPHERES_DEPLOY_DIR}/SKSE/Plugins/"
		COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_PDB_FILE:${PROJECT_NAME}>" "${PORTALSPHERES_DEPLOY_DIR}/SKSE/Plugins/"
		COMMAND "${CMAKE_COMMAND}" -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/data" "${PORTALSPHERES_DEPLOY_DIR}"
		COMMENT "Deploying PortalSpheres to ${PORTALSPHERES_DEPLOY_DIR}"
		VERBATIM
	)
endif()
