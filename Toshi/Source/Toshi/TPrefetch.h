#pragma once

// Barnyard-NX: software prefetch for the engine's pointer walks.
//
// A prefetch only asks the memory system for a line; its result is never used as data, so it cannot change what the
// game computes, and on AArch64 (PRFM) it cannot fault. Every address handed to these macros is computed from objects
// the game is about to use (the next packets of a list it is walking, the next bone of a loop it is in), read through
// pointers that are live at that moment: nothing is read through a guessed pointer.
//
// BNX_PREFETCH asks for the line into L1 (PRFM PLDL1KEEP), BNX_PREFETCH_L2 into L2 only (PLDL2KEEP), for lines that are
// needed later: few L1 misses can be outstanding on the Cortex-A57, and a prefetch that finds none free waits.
//
// g_bBnxPrefetch is the A/B switch (deko3d.ini prefetch=0 turns every prefetch off at run time).

#include "Toshi/Typedefs.h"

extern TBOOL g_bBnxPrefetch;

#if defined( __GNUC__ ) || defined( __clang__ )
#  define BNX_PREFETCH( ADDRESS )    ( g_bBnxPrefetch ? __builtin_prefetch( ( const void* )( ADDRESS ), 0, 3 ) : (void)0 )
#  define BNX_PREFETCH_L2( ADDRESS ) ( g_bBnxPrefetch ? __builtin_prefetch( ( const void* )( ADDRESS ), 0, 2 ) : (void)0 )
#else
#  define BNX_PREFETCH( ADDRESS )    ( (void)0 )
#  define BNX_PREFETCH_L2( ADDRESS ) ( (void)0 )
#endif
