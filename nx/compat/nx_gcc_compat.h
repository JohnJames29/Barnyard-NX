// Barnyard-NX: force-included first in every translation unit of the Switch (GCC/AArch64) build.
// Maps the MSVC-only keywords the decompiled code uses to GCC equivalents. Keep it minimal.
#pragma once

#if !defined( __GNUC__ ) || defined( _MSC_VER )
#  error nx_gcc_compat.h is only for the GCC builds
#endif

#define __forceinline  inline __attribute__( ( always_inline ) )
#define __declspec( X ) __NX_DECLSPEC_##X
#define __NX_DECLSPEC_noinline     __attribute__( ( noinline ) )
#define __NX_DECLSPEC_dllexport
#define __NX_DECLSPEC_dllimport
#define __NX_DECLSPEC_novtable
#define __NX_DECLSPEC_empty_bases
#define __NX_DECLSPEC_selectany    __attribute__( ( weak ) )
#define __NX_DECLSPEC_naked        __attribute__( ( naked ) )
#define __NX_DECLSPEC_noreturn     __attribute__( ( noreturn ) )
#define __NX_DECLSPEC_thread       __thread
#define __NX_DECLSPEC_align( N )   __attribute__( ( aligned( N ) ) )

#define __thiscall
#define __stdcall
#define __cdecl
#define __fastcall
#define __CRTDECL
#define __debugbreak() __builtin_trap()

// newlib's math.h defines MAXFLOAT, which TMath declares as a constant
#include <math.h>
#undef MAXFLOAT

#define __int64 long long

