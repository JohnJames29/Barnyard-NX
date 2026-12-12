#pragma once
// Barnyard-NX: Switch platform services used by the engine and the game.

// sdmc:/switch/Barnyard-NX, the folder of the NRO; the game's Data folder is inside it
const char* Switch_GetDataRoot();

// sdmc:/switch/Barnyard-NX/Save
const char* Switch_GetSaveRoot();

// Writes to the log file (sdmc:/switch/Barnyard-NX/Barnyard-NX.log) and to nxlink/the debug output
void Switch_Log( const char* a_szString );
void Switch_LogDiagnostic( const char* a_szLevel, const char* a_szFormat, ... );

// Called by the window every frame: applet messages (HOME, sleep, focus), returns false when the system asks to exit
bool Switch_PumpApplet();

// True while the application has focus (not on the HOME menu)
bool Switch_IsFocused();

// Vertical blanks per frame: 2 = 30 FPS with even pacing (the target, docs/performance.md), 1 = up to 60 FPS.
// Set at configure time with -DBNX_SWAP_INTERVAL=<n>.
#ifndef BNX_SWAP_INTERVAL
#  define BNX_SWAP_INTERVAL 2
#endif

// The current swap interval (BNX_SWAP_INTERVAL until the graphics options set another one)
int Switch_GetSwapInterval();

// Applied before the next frame is presented (Options > Graphics > Frame rate limit: 2 = 30 FPS, 1 = 60 FPS)
void Switch_SetSwapInterval( int a_iInterval );
