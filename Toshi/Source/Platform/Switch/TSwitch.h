#pragma once
// Barnyard-NX: Switch platform services used by the engine and the game.

// sdmc:/switch/Barnyard-NX, the folder of the NRO; the game's Data folder is inside it
const char* Switch_GetDataRoot();

// sdmc:/switch/Barnyard-NX/Save (a development build's own folder with BNX_DEV_ROOT)
const char* Switch_GetSaveRoot();

// Where settings, the log and benchmark files are written: the data root, or BNX_DEV_ROOT in a development build
const char* Switch_GetWriteRoot();

// Writes to the log file (sdmc:/switch/Barnyard-NX/Barnyard-NX.log) and to nxlink/the debug output
// The text is copied and written by a low-priority thread about every 100 ms (no SD card access on the caller's thread)
void Switch_Log( const char* a_szString );
void Switch_LogDiagnostic( const char* a_szLevel, const char* a_szFormat, ... );

// Writes what the log thread has not written yet, from the calling thread (fatal errors, exit)
void Switch_LogFlush();

// Bytes of log lines and file rows lost because the ring was full
unsigned long long Switch_LogDroppedBytes();

// A file written by the log thread: created empty (truncated), then appended to. Returns its handle, or -1
int  Switch_FileOpenAsync( const char* a_szPath );
void Switch_FileAppendAsync( int a_iFile, const char* a_pData, unsigned int a_uiLength );

// Samples the calling thread's program counter about once a millisecond into profile-NNN.txt (deko3d.ini profile=1)
void Switch_ProfilerStart();

// The integer value of a "key=value" line of deko3d.ini in the data root, or a_iDefault without one
int Switch_GetIniInt( const char* a_szKey, int a_iDefault );

// The system tick (19.2 MHz)
unsigned long long Switch_GetTick();

// deko3d builds: a GPU timestamp named a_szName in the frame being recorded (deko3d.ini gputimers=1 and bench=1)
void Switch_GpuMark( const char* a_szName );

// Frame pacing (TFramePacing_Switch.cpp): the main loop's frame stages, the slow frames, the display's refreshes
enum
{
	SWITCH_FRAME_PACE,    // waiting for the display's refresh (deko3d.ini pacing=1)
	SWITCH_FRAME_APPLET,  // applet messages, docking, the pads
	SWITCH_FRAME_LOGIC,   // the game's tasks until the renderer begins the scene
	SWITCH_FRAME_RECORD,  // recording the frame's commands
	SWITCH_FRAME_ACQUIRE, // waiting for a swapchain image
	SWITCH_FRAME_SUBMIT,  // the last submit
	SWITCH_FRAME_PRESENT, // queueing the image
	SWITCH_FRAME_STATS,   // statistics and logging
	SWITCH_FRAME_FENCE,   // waiting for the GPU to finish the frame before the previous one
	SWITCH_FRAME_AFTER,   // the game's tasks after the present
	SWITCH_FRAME_STAGES
};

void Switch_FrameBegin();                                   // the main loop, at the start of each frame
void Switch_FrameMark( int a_iStage );                      // the time since the previous mark goes to a_iStage
void Switch_FrameInputRead();                               // the pads this frame's logic uses were just read
void Switch_FrameSetGpuSerial( const volatile void* a_pSerial ); // where the GPU writes the serial of the frame it finished
void Switch_FrameSetGpuTimes( const volatile void* a_pRing, unsigned int a_uiFrames ); // per serial: GPU start and end reports
void Switch_FrameBeforePresent(); // pacephase: holds the queue until the refresh after the release
void Switch_FramePresented( unsigned int a_uiSerial, float a_fGpuMs, unsigned int a_uiDraws, unsigned int a_uiUploadKiB );
void Switch_FrameReport();                                  // a [pacing] line (bench=1 or pacingstats=1)
void Switch_FrameGpuDone( unsigned int a_uiSerial, unsigned long long a_uiTick ); // the CPU saw the frame's fence signalled
int  Switch_FrameCurrentStage( unsigned long long* a_pStartTick ); // the stage marked last, and when
void Switch_PadsPolled();
bool Switch_PadsPolledThisFrame();
void Switch_UpdatePads();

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
