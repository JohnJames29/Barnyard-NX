# Barnyard-NX: native AArch64 Nintendo Switch build (devkitA64 + libnx).
# Configure: cmake -S nx -B build-switch -G "Unix Makefiles" -DCMAKE_TOOLCHAIN_FILE=/opt/devkitpro/cmake/Switch.cmake
# The PC builds keep using premake; this file only covers the Switch.
cmake_minimum_required( VERSION 3.20 )
project( BarnyardNX C CXX )

if( NOT NINTENDO_SWITCH )
	message( FATAL_ERROR "Use the devkitPro Switch toolchain file (/opt/devkitpro/cmake/Switch.cmake)" )
endif()

set( ROOT ${CMAKE_CURRENT_SOURCE_DIR}/.. )
set( CMAKE_CXX_STANDARD 23 ) # C++23: static locals of TASSERT in constexpr functions (MSVC allows them)
set( CMAKE_CXX_STANDARD_REQUIRED ON )
# Windows hosts: the object list of the game is longer than a command line
set( CMAKE_CXX_USE_RESPONSE_FILE_FOR_OBJECTS ON )
set( CMAKE_C_USE_RESPONSE_FILE_FOR_OBJECTS ON )

if( NOT CMAKE_BUILD_TYPE )
	set( CMAKE_BUILD_TYPE Release )
endif()

set( BNX_VERSION "1.0.0" )
option( BNX_DIAG "Diagnostic build: keep warnings instead of -w" OFF )
option( BNX_LAYOUT_DIAG "Diagnostic build: check all TSTATICASSERTs of the game" OFF )
option( BNX_FINAL "Shipping build: disable the developer menu and verbose tracing" ON )
# BNX_LTO: measured slower under Ryujinx (2026-12-13, Whole World Bike Race, same work counts: instances 4.4-4.7 ms
# against 3.2-3.5, trees 2.1-2.2 against 1.6-1.7). Off until a console A/B says otherwise
option( BNX_LTO "Link-time optimisation of the whole executable (gcc -flto)" OFF )
if( BNX_LTO )
	set( CMAKE_INTERPROCEDURAL_OPTIMIZATION ON )
endif()
# BNX_O3: -O3 instead of -O2 for Release. Under Ryujinx (2026-12-14, Whole World Bike Race start, same work counts)
# CPU record 7.20-7.42 ms against 7.41-7.70, within the run-to-run spread, for a 4% larger executable (14.86 MB
# against 14.28 MB), which costs instruction cache on the console. Off until a console A/B says otherwise
option( BNX_O3 "Optimise Release builds with -O3" OFF )
if( BNX_O3 )
	string( REPLACE "-O2" "-O3" CMAKE_C_FLAGS_RELEASE "${CMAKE_C_FLAGS_RELEASE}" )
	string( REPLACE "-O2" "-O3" CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE}" )
endif()
# BNX_DEV_ROOT: a development build that writes its saves, log, settings and benchmark files only to this folder
# (for example sdmc:/switch/Barnyard-NX-dev) and reads the game's data from sdmc:/switch/Barnyard-NX, so it can run
# on a console beside the installed release without touching its saves. Empty: the release layout
set( BNX_DEV_ROOT "" CACHE STRING "Development build's own folder for everything it writes (empty: the release layout)" )
set( BNX_RENDERER "deko3d" CACHE STRING "Renderer: gl (OpenGL through Mesa nouveau) or deko3d (native, Toshi/Source/Platform/DK)" )
set_property( CACHE BNX_RENDERER PROPERTY STRINGS gl deko3d )
if( NOT BNX_RENDERER MATCHES "^(gl|deko3d)$" )
	message( FATAL_ERROR "BNX_RENDERER must be gl or deko3d" )
endif()
set( BNX_SWAP_INTERVAL 2 CACHE STRING "Vertical blanks per frame: 2 = even 30 FPS (the target), 1 = up to 60 FPS" )

#--------------------------------------------------------------------------------------------------
# Shared settings (mirror of Workspace.lua for the Switch)
#--------------------------------------------------------------------------------------------------
add_library( bnx_settings INTERFACE )

target_compile_definitions( bnx_settings INTERFACE
	TOSHI_SKU_SWITCH
	TOSHI_SKU_POSIX
	$<$<BOOL:${BNX_FINAL}>:TOSHI_FINAL>
	BNX_SWAP_INTERVAL=${BNX_SWAP_INTERVAL}
	$<$<BOOL:${BNX_DEV_ROOT}>:BNX_DEV_ROOT="${BNX_DEV_ROOT}">
	TRENDERINTERFACE_GL
	$<$<STREQUAL:${BNX_RENDERER},deko3d>:BNX_DEKO3D>
	BARNYARD_COMMUNITY_PATCH
	USE_ATOMIC
	NOMINMAX
	BAN_OPCODE_AUTOLINK
	ICE_NO_DLL
	_CRT_SECURE_NO_WARNINGS
	$<$<CONFIG:Debug>:TOSHI_DEBUG>
	$<$<CONFIG:Release>:TOSHI_RELEASE>
	$<$<CONFIG:RelWithDebInfo>:TOSHI_RELEASE>
	$<$<CONFIG:MinSizeRel>:TOSHI_FINAL>
)

target_include_directories( bnx_settings INTERFACE
	${CMAKE_CURRENT_SOURCE_DIR}/compat
	${ROOT}/Toshi/Source
	${ROOT}/Toshi/Source/Platform/WASM/Compat
	${ROOT}/Toshi/Vendor/fmod/include
	${ROOT}/Toshi/Vendor/stb
)

target_compile_options( bnx_settings INTERFACE
	-fshort-wchar            # TWCHAR must be 2 bytes: UTF-16 strings in the TRB data
	-fno-builtin-wcslen      # newlib's wide functions expect 4-byte characters
	-fno-strict-aliasing
	-fno-exceptions
	-fpermissive
	# BNX_DIAG=ON: show the LP64 diagnostics that -fpermissive turns into warnings, and printf
	# argument checks (TPtr32 fields passed to %s...)
	$<$<BOOL:${BNX_DIAG}>:-Wpointer-to-int-cast>
	$<$<BOOL:${BNX_DIAG}>:-Wformat>
	$<$<NOT:$<BOOL:${BNX_DIAG}>>:-w>
	$<$<COMPILE_LANGUAGE:CXX>:-fno-rtti>
)

#--------------------------------------------------------------------------------------------------
# OPCODE
#--------------------------------------------------------------------------------------------------
file( GLOB_RECURSE OPCODE_SRC ${ROOT}/Toshi/Vendor/Opcode/Source/*.cpp )
add_library( opcode STATIC ${OPCODE_SRC} )
target_link_libraries( opcode PRIVATE bnx_settings )
target_compile_options( opcode PRIVATE "SHELL:-include nx_gcc_compat.h" )
target_include_directories( opcode PUBLIC ${ROOT}/Toshi/Vendor/Opcode/Source )

#--------------------------------------------------------------------------------------------------
# Toshi
#--------------------------------------------------------------------------------------------------
set( TOSHI_DIRS Core Toshi ToshiTools File Math Input Render T2Locale Thread Plugins GUI TGUI )
set( TOSHI_SRC ${ROOT}/Toshi/Source/ToshiPCH.cpp )
foreach( D ${TOSHI_DIRS} )
	file( GLOB_RECURSE S ${ROOT}/Toshi/Source/${D}/*.cpp )
	list( APPEND TOSHI_SRC ${S} )
endforeach()
file( GLOB_RECURSE S ${ROOT}/Toshi/Source/Platform/GL/*.cpp ${ROOT}/Toshi/Source/Platform/Switch/*.cpp ${ROOT}/Toshi/Source/Platform/WASM/Input/*.cpp )
list( APPEND TOSHI_SRC ${S} ${ROOT}/Toshi/Source/Platform/WASM/TThread_WASM.cpp
	${ROOT}/Toshi/Source/Platform/WASM/TStringHelper_WASM.cpp
	${ROOT}/Toshi/Source/Platform/WASM/T2Atomic_WASM.cpp )
list( FILTER TOSHI_SRC EXCLUDE REGEX "/(TMSWindow|TMouse_GL)\\.cpp$" )
if( BNX_RENDERER STREQUAL "deko3d" )
	# The same TRenderGLInterface, drawn with deko3d; the shaders are the GL ones compiled to DKSH
	# (nx/generated/dk_shaders.inc, made by nx/tools/dk_shaders.py)
	list( FILTER TOSHI_SRC EXCLUDE REGEX "/TRenderInterface_GL\\.cpp$" )
	list( APPEND TOSHI_SRC ${ROOT}/Toshi/Source/Platform/DK/TRenderInterface_DK.cpp )
	# BNX_DK_VALIDATE links the debug libdeko3d, which reports every misuse of the API through the device's
	# debug callback (TERROR in the log); for test builds only
	option( BNX_DK_VALIDATE "Link the validating debug build of deko3d" OFF )
	if( BNX_DK_VALIDATE )
		set( BNX_GFX_LIBS deko3dd )
	else()
		set( BNX_GFX_LIBS deko3d )
	endif()
else()
	set( BNX_GFX_LIBS glad EGL glapi drm_nouveau )
endif()

find_package( PkgConfig REQUIRED )
pkg_check_modules( SDL2 REQUIRED IMPORTED_TARGET sdl2 )

add_library( toshi STATIC ${TOSHI_SRC} )
target_link_libraries( toshi PUBLIC bnx_settings PkgConfig::SDL2 ${BNX_GFX_LIBS} )
target_include_directories( toshi PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/generated )
target_compile_definitions( toshi PRIVATE TOSHI_USER_ENGINE MODAPI_HOST )
# Legal notice splash image, embedded with .incbin (Toshi/Source/Platform/Switch/TLegalNotice_Switch.cpp)
set_source_files_properties( ${ROOT}/Toshi/Source/Platform/Switch/TLegalNotice_Switch.cpp PROPERTIES
	COMPILE_DEFINITIONS "BNX_LEGAL_NOTICE_JPG=\"${CMAKE_CURRENT_SOURCE_DIR}/legal-notice.jpg\""
	OBJECT_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/legal-notice.jpg )
set_source_files_properties( ${ROOT}/Toshi/Source/GUI/TSwitchPrompts.cpp PROPERTIES
	COMPILE_DEFINITIONS "BNX_PROMPT_ATLAS=\"${CMAKE_CURRENT_SOURCE_DIR}/glyphs/switch-prompts.tga\""
	OBJECT_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/glyphs/switch-prompts.tga )
target_include_directories( toshi PUBLIC ${ROOT}/Toshi/Icons ${ROOT}/Toshi/Resources )
target_compile_options( toshi PRIVATE "SHELL:-include nx_gcc_compat.h -include ToshiPCH.h" )

#--------------------------------------------------------------------------------------------------
# PrimeDebug
#--------------------------------------------------------------------------------------------------
file( GLOB_RECURSE PD_SRC ${ROOT}/PrimeDebug/Source/*.cpp )
add_library( primedebug STATIC ${PD_SRC} )
target_link_libraries( primedebug PUBLIC toshi )
target_include_directories( primedebug PUBLIC ${ROOT}/PrimeDebug/Source )
target_compile_options( primedebug PRIVATE "SHELL:-include nx_gcc_compat.h -include PrimeDebugPCH.h" )

#--------------------------------------------------------------------------------------------------
# Barnyard
#--------------------------------------------------------------------------------------------------
set( GAME_DIRS Animation Assets Cameras Debug Helpers GameInterface MiniGame GUI HUD Input Locale Memory Movie
	Render Sound SoundBank Tasks UnitMovement FX Terrain World Collision Physics FSM CVar Player Units Quests Mod )
file( GLOB GAME_SRC ${ROOT}/OpenBarnyard/Source/*.cpp )
foreach( D ${GAME_DIRS} )
	file( GLOB_RECURSE S ${ROOT}/OpenBarnyard/Source/${D}/*.cpp )
	list( APPEND GAME_SRC ${S} )
endforeach()
file( GLOB_RECURSE S
	${ROOT}/OpenBarnyard/Source/Platform/GL/*.cpp
	${ROOT}/OpenBarnyard/Source/Platform/Switch/*.cpp
	${ROOT}/OpenBarnyard/Source/Platform/WASM/Movie/*.cpp
	${ROOT}/OpenBarnyard/Source/Platform/WASM/Sound/*.cpp )
list( APPEND GAME_SRC ${S}
	${ROOT}/OpenBarnyard/Source/Platform/Windows/ARenderer_Win.cpp
	${ROOT}/OpenBarnyard/Source/Platform/Windows/ADisplayModes_Win.cpp
	${ROOT}/OpenBarnyard/Source/Platform/Windows/Input/AInputHandler_Win.cpp )
list( FILTER GAME_SRC EXCLUDE REGEX "/Mod/(AModLoader|AModHooks|AModExports)\\.cpp$" )
list( FILTER GAME_SRC EXCLUDE REGEX "/Mod/ImGui/" )
list( REMOVE_DUPLICATES GAME_SRC )

add_executable( Barnyard-NX ${GAME_SRC} )
# Whole archive: Toshi classes that are only created by name (TClass::Find, e.g. TInputWASMInterface)
# have no other reference, a plain static link would drop them and their TClass registration
target_link_libraries( Barnyard-NX PRIVATE primedebug toshi opcode )
target_link_options( Barnyard-NX PRIVATE "LINKER:--whole-archive" "$<TARGET_FILE:toshi>" "LINKER:--no-whole-archive" )
target_compile_definitions( Barnyard-NX PRIVATE MODAPI_HOST $<$<BOOL:${BNX_LAYOUT_DIAG}>:BNX_LAYOUT_DIAG> ) # BNX_LAYOUT_DIAG: every TSTATICASSERT of the game
set_source_files_properties( ${ROOT}/OpenBarnyard/Source/AppBoot.cpp PROPERTIES COMPILE_DEFINITIONS "BNX_VERSION=\"${BNX_VERSION}\"" )
target_include_directories( Barnyard-NX PRIVATE
	${ROOT}/OpenBarnyard/Source
	${ROOT}/Toshi/Resources
	${ROOT}/Shared/Source
	${ROOT}/Toshi/Vendor/Opcode/source
	${ROOT}/Toshi/Vendor/imgui )
target_compile_options( Barnyard-NX PRIVATE "SHELL:-include nx_gcc_compat.h -include pch.h" )


if( BNX_DEV_ROOT )
	set( BNX_TITLE "Barnyard-NX (dev)" )
else()
	set( BNX_TITLE "Barnyard-NX" )
endif()
nx_generate_nacp( Barnyard-NX.nacp NAME "${BNX_TITLE}" AUTHOR "JohnJames" VERSION ${BNX_VERSION} )
# NRO icon: 256x256 baseline JPEG. nx/icon-local.jpg (the user's own icon art, kept out of Git like the game
# assets) is used when present, otherwise the generic nx/icon.jpg
if( EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/icon-local.jpg )
	set( BNX_ICON ${CMAKE_CURRENT_SOURCE_DIR}/icon-local.jpg )
else()
	set( BNX_ICON ${CMAKE_CURRENT_SOURCE_DIR}/icon.jpg )
endif()
message( STATUS "Barnyard-NX NRO icon: ${BNX_ICON}" )
nx_create_nro( Barnyard-NX NACP Barnyard-NX.nacp ICON ${BNX_ICON} )
