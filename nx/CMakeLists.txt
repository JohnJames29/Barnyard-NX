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

set( BNX_VERSION "0.92.0" )
option( BNX_DIAG "Diagnostic build: keep warnings instead of -w" OFF )
option( BNX_LAYOUT_DIAG "Diagnostic build: check all TSTATICASSERTs of the game" OFF )
option( BNX_FINAL "Shipping build: disable the developer menu and verbose tracing" ON )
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
	TRENDERINTERFACE_GL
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

find_package( PkgConfig REQUIRED )
pkg_check_modules( SDL2 REQUIRED IMPORTED_TARGET sdl2 )

add_library( toshi STATIC ${TOSHI_SRC} )
target_link_libraries( toshi PUBLIC bnx_settings PkgConfig::SDL2 glad EGL glapi drm_nouveau )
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


nx_generate_nacp( Barnyard-NX.nacp NAME "Barnyard-NX" AUTHOR "JohnJames" VERSION ${BNX_VERSION} )
# NRO icon: 256x256 baseline JPEG. nx/icon-local.jpg (the user's own icon art, kept out of Git like the game
# assets) is used when present, otherwise the generic nx/icon.jpg
if( EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/icon-local.jpg )
	set( BNX_ICON ${CMAKE_CURRENT_SOURCE_DIR}/icon-local.jpg )
else()
	set( BNX_ICON ${CMAKE_CURRENT_SOURCE_DIR}/icon.jpg )
endif()
message( STATUS "Barnyard-NX NRO icon: ${BNX_ICON}" )
nx_create_nro( Barnyard-NX NACP Barnyard-NX.nacp ICON ${BNX_ICON} )
