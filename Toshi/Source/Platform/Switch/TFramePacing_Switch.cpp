// Barnyard-NX: frame pacing on the Switch: what each frame spent its time on, the slow frames with the frames around
// them, the display's refreshes, which frame each refresh showed, input-to-display latency, and (deko3d.ini pacing=1)
// frames started on the display's refresh instead of when the swapchain lets the game run ahead.
//
// Written for this port; the methods follow what other Switch ports measured and documented (docs/deko3d-assessment.md,
// "Frame pacing"): a thread on the display's vsync event, a frame number written by the GPU at the end of each frame,
// and a short in-memory history of frame stages, written out (by the log thread) for the frames around a slow one.
#include "ToshiPCH.h"
#include "TSwitch.h"

#include <switch.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <malloc.h>

namespace
{

constexpr TUINT32 HISTORY      = 512; // frames of stage history (a power of two)
constexpr TUINT32 SERIALS      = 64;  // presented frames the display may still show (a power of two)
constexpr TUINT32 HITCH_BEFORE = 12;  // frames written before a slow one
constexpr TUINT32 HITCH_AFTER  = 6;   // and after it
constexpr TUINT32 MAX_HITCHES  = 400; // slow-frame reports a session
constexpr TUINT32 CSV_DELAY    = 8;   // frames: a frame's row is written once the display has shown it

const TCHAR* const s_aszStages[ SWITCH_FRAME_STAGES ] = { "pace", "applet", "logic", "record", "acquire", "submit", "present", "stats", "fence", "after" };

struct FRAMEREC
{
	TUINT32 uiFrame;      // the main loop's frame number
	TUINT32 uiSerial;     // the renderer's latest present in it (0: none)
	TUINT32 uiPresents;   // presents in it (more than one while loading)
	TUINT64 uiStart;      // tick it started (Switch_FrameBegin)
	TUINT64 uiRelease;    // tick it was released (after the pace wait): the times below are after it
	TUINT64 uiInput;      // tick of the pad read its logic used
	TUINT64 uiShown;      // tick of the refresh that showed its image (0: not known)
	TFLOAT  afStage[ SWITCH_FRAME_STAGES ];
	TFLOAT  fFrameMs;     // start to the next frame's start
	TFLOAT  fCpuMs;       // the main thread's own CPU time in it (InfoType_ThreadTickCount): the rest of fFrameMs it waited
	TFLOAT  fGpuMs;       // GPU time of the frame two frames before it (the latest fence waited for)
	TFLOAT  fGpuBeginMs;  // the GPU's own timestamps of this frame's start and end, after the release (an origin of its own)
	TFLOAT  fGpuEndMs;
	TFLOAT  fPresentMs;   // the image queued, after the release
	TFLOAT  fGpuDoneMs;
	TUINT8  uiBehind;     // the window's queue had an older image waiting when this one was queued   // the frame's fence seen signalled by the CPU, after the release (TRenderInterface_DK.cpp)
	TUINT32 uiDraws;
	TUINT32 uiUploadKiB;
	TUINT16 uiHold;       // refreshes its image stayed on screen (0: not known)
	TUINT16 uiQueue;      // presented images not shown yet, its own included, when it presented
};

struct SERIALREC
{
	TUINT32 uiSerial;
	TUINT32 uiFrame;
	TUINT64 uiInput;
	TBOOL   bBehind;  // the window had an image queued ahead of this one when it was queued (NWindow)
};

FRAMEREC  s_aHistory[ HISTORY ];
SERIALREC s_aSerials[ SERIALS ];
TUINT32   s_uiFrame;          // the frame being made
TUINT64   s_uiStageTick;      // start of the current stage
TBOOL     s_bStarted;
TINT      s_iMode;            // deko3d.ini pacing: 0 the swapchain paces, 1 frames start on the display's refresh
TINT      s_iPhaseUs;         // deko3d.ini pacephase: microseconds after the refresh (shown at the refresh after next)
TINT      s_iHitchMs;         // deko3d.ini hitchms: a slow frame (0: no reports)
TBOOL     s_bStats;           // bench=1 or pacingstats=1: the window lines and the frames CSV
TINT      s_iCsv = -1;
TUINT32   s_uiHitches, s_uiHitchesSkipped;
TUINT32   s_uiPendingHitch = ~0u;
TUINT64   s_uiLastPoll;
TUINT64   s_uiFrameInput;     // the pad read when the frame started
TBOOL     s_bPolledThisFrame;
TUINT64   s_uiThreadTicks;    // the main thread's CPU time so far
volatile TINT s_iLastMark = SWITCH_FRAME_AFTER; // the stage marked last (the sampling profiler reads it)
TFLOAT    s_afRecentMs[ 32 ];   // the latest frames' times: a slow frame is slow against them (30 FPS movies are not)

TUINT64 MainThreadTicks()
{
	u64 uiTicks = 0;
	svcGetInfo( &uiTicks, InfoType_ThreadTickCount, threadGetCurHandle(), -1 );
	return uiTicks;
}

// ---- the display (the vblank thread; s_oMutex)
Mutex                   s_oMutex;
CondVar                 s_oVblankCond;
TUINT64                 s_uiVblanks;      // refreshes counted (missed wake-ups included)
TUINT64                 s_uiVblankTick;   // tick of the latest one
const volatile TUINT32* s_pGpuSerial;     // the GPU writes each frame's serial when it is done with it
const volatile TUINT64* s_pGpuTimes;      // per serial: { count, timestamp } at the frame's start, the same at its end
TUINT32                 s_uiGpuTimes;
TUINT32                 s_uiPresented;    // latest serial presented
TUINT32                 s_uiShownSerial;  // latest serial the display showed
TUINT64                 s_uiShownVblank;  // the refresh it reached the screen at
TUINT64                 s_uiReleased;     // the refresh the latest frame started at (pacing=1)
TBOOL                   s_bDisplay;
TCHAR                   s_szDisplay[ 24 ];
Thread                  s_oThread;
ViDisplay               s_aDisplays[ 2 ];
Event                   s_aEvents[ 2 ];
TINT                    s_iDisplays;

struct WINDOWSTATS
{
	TUINT64 uiVblanks, uiMissedWakes, uiGapMin = ~0ull, uiGapMax;
	TUINT64 auiHolds[ 5 ];       // images shown for 1, 2, 3, 4+ refreshes (index 1-4)
	TUINT64 uiRepeats;           // refreshes that showed no new image while one was waiting for the GPU
	TUINT64 uiLatencySum, uiLatencyMax, uiLatencies;
	TUINT32 auiLatencyHist[ 7 ]; // input to display, in 16.7 ms steps
	TUINT64 uiQueueSum, uiQueueMax, uiQueues;
	TUINT64 uiPaceWaits, uiPaceLate, uiDrains;
	TUINT64 uiBacklogSum, uiBacklogs, uiBehind;
} s_oWindow;

TINT    s_iDrain = 1;       // deko3d.ini pacedrain: hold a release to empty a backlog of queued images
TUINT32 s_uiBehindFrames;   // images in a row queued behind an older one (the system's queue)

TFLOAT TicksToMs( TUINT64 a_uiTicks ) { return armTicksToNs( a_uiTicks ) / 1000000.0f; }

FRAMEREC& Rec( TUINT32 a_uiFrame ) { return s_aHistory[ a_uiFrame & ( HISTORY - 1 ) ]; }

FRAMEREC* RecOfSerial( TUINT32 a_uiSerial )
{
	const SERIALREC& s = s_aSerials[ a_uiSerial & ( SERIALS - 1 ) ];
	if ( s.uiSerial != a_uiSerial ) return TNULL;
	FRAMEREC& r = Rec( s.uiFrame );
	return r.uiFrame == s.uiFrame && r.uiSerial == a_uiSerial ? &r : TNULL;
}

// At each refresh: the images the GPU finished since the previous one reach the screen in order (the window's queue is
// FIFO), each at this refresh at the earliest and a swap interval after the one before it. s_oMutex held
void OnVblank( TUINT64 a_uiTick, TUINT64 a_uiCount )
{
	WINDOWSTATS& w = s_oWindow;
	w.uiVblanks += a_uiCount;

	const TUINT32 uiDone = s_pGpuSerial ? *s_pGpuSerial : 0;
	if ( !uiDone ) return;

	if ( uiDone == s_uiShownSerial )
	{
		if ( s_uiPresented > s_uiShownSerial && s_uiShownVblank + Switch_GetSwapInterval() <= s_uiVblanks ) w.uiRepeats++;
		return;
	}

	const TUINT64 uiInterval = Switch_GetSwapInterval();

	for ( TUINT32 uiSerial = s_uiShownSerial ? s_uiShownSerial + 1 : uiDone; uiSerial <= uiDone; uiSerial++ )
	{
		// The system's queue says whether an older image was still waiting when this one was queued: when none was,
		// the image is shown at the first refresh after the GPU finished it, whatever the estimate had queued
		const SERIALREC& rQueued = s_aSerials[ uiSerial & ( SERIALS - 1 ) ];
		const TBOOL      bAlone  = rQueued.uiSerial == uiSerial && !rQueued.bBehind;
		const TUINT64    uiAt    = s_uiShownVblank && !bAlone ? std::max( s_uiVblanks, s_uiShownVblank + uiInterval ) : s_uiVblanks;

		if ( s_uiShownSerial && s_uiShownVblank )
		{
			const TUINT16 uiHold = TUINT16( std::min<TUINT64>( uiAt - s_uiShownVblank, 4 ) );
			w.auiHolds[ uiHold ]++;
			if ( FRAMEREC* pPrev = RecOfSerial( s_uiShownSerial ) ) pPrev->uiHold = uiHold;
		}

		// The image shown at this refresh; images queued behind it are shown at later ones (an estimate: the
		// time of this refresh plus whole refreshes)
		const SERIALREC& rSerial = s_aSerials[ uiSerial & ( SERIALS - 1 ) ];
		if ( rSerial.uiSerial == uiSerial && rSerial.uiInput )
		{
			const TUINT64 uiShownTick = a_uiTick + ( uiAt - s_uiVblanks ) * armNsToTicks( 16666667 );
			const TUINT64 uiLatency   = armTicksToNs( uiShownTick - rSerial.uiInput ) / 1000;
			w.uiLatencySum += uiLatency;
			w.uiLatencyMax = std::max( w.uiLatencyMax, uiLatency );
			w.uiLatencies++;
			w.auiLatencyHist[ std::min<TUINT64>( uiLatency / 16667, 6 ) ]++;
			if ( FRAMEREC* p = RecOfSerial( uiSerial ) ) p->uiShown = uiShownTick;
		}

		s_uiShownSerial = uiSerial;
		s_uiShownVblank = uiAt;
	}
}

void VblankThread( void* )
{
	TUINT64 uiPeriod = armNsToTicks( 16666667 );

	for ( ;; )
	{
		// The display that shows the game: the TV docked, the panel handheld
		const TINT iWanted = ( s_iDisplays > 1 && appletGetOperationMode() == AppletOperationMode_Console ) ? 1 : 0;
		if ( R_FAILED( eventWait( &s_aEvents[ iWanted ], 200000000 ) ) ) continue; // asleep, or the display is off

		const TUINT64 uiNow = armGetSystemTick();
		mutexLock( &s_oMutex );

		TUINT64 uiCount = 1;
		if ( s_uiVblankTick )
		{
			const TUINT64 uiGap = uiNow - s_uiVblankTick;
			uiCount             = std::max<TUINT64>( 1, ( uiGap + uiPeriod / 2 ) / uiPeriod );
			if ( uiCount == 1 )
			{
				s_oWindow.uiGapMin = std::min( s_oWindow.uiGapMin, uiGap );
				s_oWindow.uiGapMax = std::max( s_oWindow.uiGapMax, uiGap );
				uiPeriod           = ( uiPeriod * 63 + uiGap ) / 64;
			}
			else
				s_oWindow.uiMissedWakes += uiCount - 1;
		}

		s_uiVblanks += uiCount;
		s_uiVblankTick = uiNow;
		OnVblank( uiNow, uiCount );
		condvarWakeAll( &s_oVblankCond );
		mutexUnlock( &s_oMutex );
	}
}

void StartDisplay()
{
	// "Default" is held by the swapchain's window; the panel and the TV by name
	const TCHAR* const aszNames[ 2 ] = { "Internal", "External" };

	for ( const TCHAR* szName : aszNames )
	{
		ViDisplay& rDisplay = s_aDisplays[ s_iDisplays ];
		if ( R_FAILED( viOpenDisplay( szName, &rDisplay ) ) ) continue;
		if ( R_FAILED( viGetDisplayVsyncEvent( &rDisplay, &s_aEvents[ s_iDisplays ] ) ) )
		{
			viCloseDisplay( &rDisplay );
			continue;
		}
		if ( s_iDisplays ) strncat( s_szDisplay, "+", sizeof( s_szDisplay ) - strlen( s_szDisplay ) - 1 );
		strncat( s_szDisplay, szName, sizeof( s_szDisplay ) - strlen( s_szDisplay ) - 1 );
		s_iDisplays++;
	}

	// With one event only, both entries are it
	if ( s_iDisplays == 1 ) s_aEvents[ 1 ] = s_aEvents[ 0 ];

	// Priority 0x20 (above the game's threads: it wakes for microseconds and its time should be the refresh's), core 2
	if ( s_iDisplays && R_SUCCEEDED( threadCreate( &s_oThread, VblankThread, TNULL, TNULL, 0x4000, 0x20, 2 ) ) && R_SUCCEEDED( threadStart( &s_oThread ) ) )
		s_bDisplay = TTRUE;

	Switch_LogDiagnostic( "pacing", "mode %d (%s), phase %d us; display vsync events: %s\n", s_iMode,
	                      s_iMode ? "frames start on the display's refresh" : "the swapchain paces", s_iPhaseUs, s_bDisplay ? s_szDisplay : "none" );
}

TINT FormatFrame( TCHAR* a_szOut, TINT a_iSize, const FRAMEREC& r, TCHAR a_cSeparator )
{
	TINT iLen = snprintf( a_szOut, a_iSize, "%u%c%u%c%.3f%c%.3f", r.uiFrame, a_cSeparator, r.uiSerial, a_cSeparator, r.fFrameMs, a_cSeparator, r.fCpuMs );
	for ( TINT k = 0; k < SWITCH_FRAME_STAGES; k++ )
		iLen += snprintf( a_szOut + iLen, a_iSize - iLen, "%c%.3f", a_cSeparator, r.afStage[ k ] );
	iLen += snprintf( a_szOut + iLen, a_iSize - iLen, "%c%.2f%c%.2f%c%.2f%c%.2f", a_cSeparator, r.fGpuBeginMs, a_cSeparator, r.fGpuEndMs, a_cSeparator,
	                  r.fPresentMs, a_cSeparator, r.fGpuDoneMs );
	iLen += snprintf( a_szOut + iLen, a_iSize - iLen, "%c%u", a_cSeparator, unsigned( r.uiBehind ) );
	iLen += snprintf( a_szOut + iLen, a_iSize - iLen, "%c%.3f%c%u%c%u%c%u%c%u%c%u%c%.2f\n", a_cSeparator, r.fGpuMs, a_cSeparator, r.uiDraws,
	                  a_cSeparator, r.uiUploadKiB, a_cSeparator, r.uiPresents, a_cSeparator, r.uiHold, a_cSeparator, r.uiQueue, a_cSeparator,
	                  r.uiShown && r.uiInput ? TicksToMs( r.uiShown - r.uiInput ) : -1.0f );
	return iLen;
}

void WriteHitch( TUINT32 a_uiSlow )
{
	const FRAMEREC& rSlow = Rec( a_uiSlow );
	TCHAR           szText[ 4096 ];
	TINT            iLen = snprintf( szText, sizeof( szText ), "[hitch] frame %u: %.2f ms. Frames around it: frame serial ms cpu", rSlow.uiFrame, rSlow.fFrameMs );
	for ( const TCHAR* szStage : s_aszStages ) iLen += snprintf( szText + iLen, sizeof( szText ) - iLen, " %s", szStage );
	iLen += snprintf( szText + iLen, sizeof( szText ) - iLen, " gpu-begin gpu-end present gpu-done behind gpu draws uploadKiB presents shown-for queue input-to-display\n" );

	for ( TUINT32 i = a_uiSlow - HITCH_BEFORE; i != a_uiSlow + HITCH_AFTER + 1 && iLen < TINT( sizeof( szText ) ) - 256; i++ )
	{
		iLen += snprintf( szText + iLen, sizeof( szText ) - iLen, "[hitch] %s", i == a_uiSlow ? "> " : "  " );
		iLen += FormatFrame( szText + iLen, sizeof( szText ) - iLen, Rec( i ), ' ' );
	}

	Switch_Log( szText );
}

} // namespace

void Switch_FrameMark( TINT a_iStage )
{
	const TUINT64 uiNow = armGetSystemTick();
	if ( s_bStarted ) Rec( s_uiFrame ).afStage[ a_iStage ] += TicksToMs( uiNow - s_uiStageTick );
	s_uiStageTick = uiNow;
	s_iLastMark   = a_iStage;
}

int Switch_FrameCurrentStage( unsigned long long* a_pStartTick )
{
	*a_pStartTick = s_uiStageTick;
	return s_iLastMark;
}

void Switch_PadsPolled()
{
	s_uiLastPoll       = armGetSystemTick();
	s_bPolledThisFrame = TTRUE;
}

TBOOL Switch_PadsPolledThisFrame()
{
	return s_bPolledThisFrame;
}

// The GPU's timestamps of a frame (614.4 MHz, the same origin as the CPU's counter), in ms after a CPU tick
static void FrameGpuTimes( FRAMEREC& r )
{
	if ( !s_pGpuTimes || !r.uiSerial ) return;
	const volatile TUINT64* p = s_pGpuTimes + ( r.uiSerial % s_uiGpuTimes ) * 4;
	const TINT64 iStartNs     = TINT64( armTicksToNs( r.uiRelease ) );
	r.fGpuBeginMs             = ( TINT64( p[ 1 ] * 625 / 384 ) - iStartNs ) / 1e6f;
	r.fGpuEndMs               = ( TINT64( p[ 3 ] * 625 / 384 ) - iStartNs ) / 1e6f;
}

void Switch_FrameSetGpuTimes( const volatile void* a_pRing, unsigned int a_uiFrames )
{
	s_pGpuTimes  = TSTATICCAST( const volatile TUINT64, a_pRing );
	s_uiGpuTimes = a_uiFrames;
}

void Switch_FrameSetGpuSerial( const volatile void* a_pSerial )
{
	s_pGpuSerial = TSTATICCAST( const volatile TUINT32, a_pSerial );
}

void Switch_FrameBegin()
{
	const TUINT64 uiNow = armGetSystemTick();

	if ( !s_bStarted )
	{
		s_iMode    = Switch_GetIniInt( "pacing", 1 );
		s_iPhaseUs = Switch_GetIniInt( "pacephase", 12000 );
		s_iDrain   = Switch_GetIniInt( "pacedrain", 1 );
		StartDisplay();

#ifndef TOSHI_FINAL
		s_iHitchMs = Switch_GetIniInt( "hitchms", 25 );
		s_bStats   = Switch_GetIniInt( "bench", 0 ) || Switch_GetIniInt( "pacingstats", 0 );
		if ( s_bStats )
		{
			TCHAR szPath[ 256 ];
			snprintf( szPath, sizeof( szPath ), "%s/deko3d-frames.csv", Switch_GetWriteRoot() );
			s_iCsv = Switch_FileOpenAsync( szPath );
			TCHAR szHeader[ 512 ];
			TINT  iLen = snprintf( szHeader, sizeof( szHeader ), "frame,serial,frame_ms,cpu_ms" );
			for ( const TCHAR* szStage : s_aszStages ) iLen += snprintf( szHeader + iLen, sizeof( szHeader ) - iLen, ",%s_ms", szStage );
			iLen += snprintf( szHeader + iLen, sizeof( szHeader ) - iLen, ",gpu_begin_ms,gpu_end_ms,present_at_ms,gpu_done_ms,behind,gpu_ms,draws,upload_kib,presents,shown_for,queue,input_to_display_ms\n" );
			Switch_FileAppendAsync( s_iCsv, szHeader, iLen );
		}

		s_uiThreadTicks = MainThreadTicks();
#endif
		s_bStarted = TTRUE;
	}
	else
	{
#ifndef TOSHI_FINAL
		// The previous frame ends here
		FRAMEREC& rPrev = Rec( s_uiFrame );
		rPrev.afStage[ SWITCH_FRAME_AFTER ] += TicksToMs( uiNow - s_uiStageTick );
		rPrev.fFrameMs = TicksToMs( uiNow - rPrev.uiStart );
		const TUINT64 uiThreadTicks = MainThreadTicks();
		rPrev.fCpuMs     = TicksToMs( uiThreadTicks - s_uiThreadTicks );
		s_uiThreadTicks  = uiThreadTicks;

		// Slow: over hitchms and over 1.5 times the median of the 32 frames before it
		TFLOAT afSorted[ 32 ];
		memcpy( afSorted, s_afRecentMs, sizeof( afSorted ) );
		std::nth_element( afSorted, afSorted + 16, afSorted + 32 );
		s_afRecentMs[ s_uiFrame & 31 ] = rPrev.fFrameMs;

		if ( s_iHitchMs && rPrev.fFrameMs > s_iHitchMs && rPrev.fFrameMs > 1.5f * afSorted[ 16 ] && s_uiPendingHitch == ~0u && s_uiFrame > HITCH_BEFORE + 120 )
		{
			if ( s_uiHitches < MAX_HITCHES ) s_uiPendingHitch = s_uiFrame;
			else s_uiHitchesSkipped++;
		}

		// The GPU has finished the frames a few back: their GPU times
		FrameGpuTimes( Rec( s_uiFrame - 4 ) );

		if ( s_uiPendingHitch != ~0u && s_uiFrame >= s_uiPendingHitch + HITCH_AFTER + 1 )
		{
			WriteHitch( s_uiPendingHitch );
			s_uiHitches++;
			s_uiPendingHitch = ~0u;
		}

		if ( s_iCsv >= 0 && s_uiFrame >= CSV_DELAY )
		{
			TCHAR      szLine[ 384 ];
			const TINT iLen = FormatFrame( szLine, sizeof( szLine ), Rec( s_uiFrame - CSV_DELAY ), ',' );
			Switch_FileAppendAsync( s_iCsv, szLine, iLen );
		}
#endif

		s_uiFrame++;
	}

	FRAMEREC& r = Rec( s_uiFrame );
	memset( &r, 0, sizeof( r ) );
	r.uiFrame          = s_uiFrame;
	r.uiStart          = uiNow;
	s_uiStageTick      = uiNow;
	s_bPolledThisFrame = TFALSE;

	// pacing=1: the frame starts at the refresh after the one the previous frame started at (a swap interval of
	// refreshes later), so the game cannot run ahead of the display and fill the swapchain's queue. A frame that ends
	// late starts at once
	if ( s_iMode == 1 && s_bDisplay )
	{
		mutexLock( &s_oMutex );
		TUINT64 uiTarget = s_uiReleased + Switch_GetSwapInterval();

		// Images queued ahead of the display (the FIFO model of OnVblank): the latest finished image is shown
		// refreshes from now. Once frames come one a refresh such a backlog stays (a load or a slow frame leaves it,
		// the swapchain never blocks to drain it) and each image waits that many refreshes more. Holding one release
		// a refresh lets the display take a queued image without a new one behind it: one refresh of latency less,
		// no refresh without a new image while the backlog lasts
		const TUINT64 uiBacklog = s_uiShownVblank > s_uiVblanks ? s_uiShownVblank - s_uiVblanks : 0;
		s_oWindow.uiBacklogSum += uiBacklog;
		s_oWindow.uiBacklogs++;
		if ( s_iDrain && s_uiBehindFrames >= 30 )
		{
			uiTarget++;
			s_uiBehindFrames = 0;
			s_oWindow.uiDrains++;
		}

		if ( s_uiReleased && s_uiVblanks >= uiTarget )
			s_oWindow.uiPaceLate++;
		else
		{
			const TUINT64 uiDeadline = armGetSystemTick() + armNsToTicks( 100000000 );
			while ( s_uiVblanks < uiTarget && armGetSystemTick() < uiDeadline )
				condvarWaitTimeout( &s_oVblankCond, &s_oMutex, 20000000 );
			s_oWindow.uiPaceWaits++;
		}

		s_uiReleased                = s_uiVblanks;
		const TUINT64 uiReleaseTick = s_uiVblankTick + armNsToTicks( TUINT64( std::max( s_iPhaseUs, 0 ) ) * 1000 );
		mutexUnlock( &s_oMutex );

		// pacephase: the frame starts that long after the refresh it was released at (not after the wait, which a
		// frame that ended late skips: its CPU time would add to the phase)
		const TUINT64 uiNowTick = armGetSystemTick();
		if ( s_iPhaseUs > 0 && uiNowTick < uiReleaseTick ) svcSleepThread( TINT64( armTicksToNs( uiReleaseTick - uiNowTick ) ) );
	}

	Switch_FrameMark( SWITCH_FRAME_PACE );
	r.uiRelease = s_uiStageTick;
}

// pacephase: a frame released that long after a refresh is shown at the refresh after the next one. An image queued and
// finished before the next refresh would be shown there instead (a light frame: a menu, a small minigame), and frames
// that land either side of it would take turns being held and dropped. The queue waits for that refresh: every frame
// is shown the same time after its release
void Switch_FrameBeforePresent()
{
	if ( s_iMode != 1 || !s_bDisplay || s_iPhaseUs <= 0 ) return;

	mutexLock( &s_oMutex );
	const TUINT64 uiDeadline = armGetSystemTick() + armNsToTicks( 50000000 );
	while ( s_uiVblanks <= s_uiReleased && armGetSystemTick() < uiDeadline )
		condvarWaitTimeout( &s_oVblankCond, &s_oMutex, 20000000 );
	mutexUnlock( &s_oMutex );
}

// The CPU saw the frame of a_uiSerial's fence signalled at a_uiTick (the renderer's fence thread)
void Switch_FrameGpuDone( unsigned int a_uiSerial, unsigned long long a_uiTick )
{
	mutexLock( &s_oMutex );
	if ( FRAMEREC* p = RecOfSerial( a_uiSerial ) )
		if ( p->uiRelease && a_uiTick > p->uiRelease ) p->fGpuDoneMs = TicksToMs( a_uiTick - p->uiRelease );
	mutexUnlock( &s_oMutex );
}

// The pads are read once the frame may start: its logic uses this read
void Switch_FrameInputRead()
{
	s_uiFrameInput = s_uiLastPoll;
}

void Switch_FramePresented( TUINT32 a_uiSerial, TFLOAT a_fGpuMs, TUINT32 a_uiDraws, TUINT32 a_uiUploadKiB )
{
	FRAMEREC& r = Rec( s_uiFrame );
	r.uiSerial  = a_uiSerial;
	r.uiInput   = s_uiFrameInput ? s_uiFrameInput : s_uiLastPoll;
	r.fGpuMs    = a_fGpuMs;
	r.uiDraws += a_uiDraws;
	r.uiUploadKiB += a_uiUploadKiB;
	r.uiPresents++;
	r.fPresentMs = r.uiRelease ? TicksToMs( armGetSystemTick() - r.uiRelease ) : 0.0f;

	if ( s_bDisplay )
	{
		mutexLock( &s_oMutex );
		SERIALREC& s  = s_aSerials[ a_uiSerial & ( SERIALS - 1 ) ];
		s.uiSerial    = a_uiSerial;
		s.uiFrame     = s_uiFrame;
		s.uiInput     = r.uiInput;
		s.bBehind     = nwindowGetDefault()->consumer_running_behind;
		r.uiBehind    = s.bBehind;
		s_uiBehindFrames = s.bBehind ? s_uiBehindFrames + 1 : 0;
		s_oWindow.uiBehind += s.bBehind;
		s_uiPresented = a_uiSerial;

		const TUINT32 uiQueue = a_uiSerial > s_uiShownSerial ? a_uiSerial - s_uiShownSerial : 0;
		r.uiQueue             = TUINT16( uiQueue );
		s_oWindow.uiQueueSum += uiQueue;
		s_oWindow.uiQueueMax = std::max<TUINT64>( s_oWindow.uiQueueMax, uiQueue );
		s_oWindow.uiQueues++;
		mutexUnlock( &s_oMutex );
	}
}

// One line about the display's cadence since the previous one (the renderer's benchmark window)
void Switch_FrameReport()
{
	if ( !s_bDisplay || !s_bStats ) return;

	// Memory, for growth over a long run: the C heap in use and the process's used memory (svcGetInfo)
	{
		const struct mallinfo oHeap = mallinfo();
		u64                   uiUsed = 0, uiTotal = 0;
		svcGetInfo( &uiUsed, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0 );
		svcGetInfo( &uiTotal, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0 );
		Switch_LogDiagnostic( "memory", "heap %zu KiB in use, %zu KiB free in the arena; process %llu of %llu MiB\n", size_t( oHeap.uordblks ) / 1024,
		                      size_t( oHeap.fordblks ) / 1024, (unsigned long long)( uiUsed >> 20 ), (unsigned long long)( uiTotal >> 20 ) );
	}

	mutexLock( &s_oMutex );
	const WINDOWSTATS w = s_oWindow;
	s_oWindow           = WINDOWSTATS();
	mutexUnlock( &s_oMutex );

	if ( !w.uiVblanks ) return;

	Switch_LogDiagnostic( "pacing", "mode %d: %llu refreshes (%s, gaps %.3f-%.3f ms, %llu missed wake-ups); images shown for 1/2/3/4+ refreshes "
	                                "%llu/%llu/%llu/%llu, %llu repeated refreshes; queue at present %.2f avg, %llu max; input to display %.1f ms avg, "
	                                "%.1f max, 0-17/17-33/33-50/50-67/67-83/83-100/100+ ms %u/%u/%u/%u/%u/%u/%u; paced %llu, started late %llu, backlog %.2f, behind %llu, drains %llu; "
	                                "slow frames %u reported, %u not; log dropped %llu B\n",
	                      s_iMode, (unsigned long long)w.uiVblanks, s_szDisplay, TicksToMs( w.uiGapMin == ~0ull ? 0 : w.uiGapMin ), TicksToMs( w.uiGapMax ),
	                      (unsigned long long)w.uiMissedWakes, (unsigned long long)w.auiHolds[ 1 ], (unsigned long long)w.auiHolds[ 2 ],
	                      (unsigned long long)w.auiHolds[ 3 ], (unsigned long long)w.auiHolds[ 4 ], (unsigned long long)w.uiRepeats,
	                      w.uiQueues ? TFLOAT( w.uiQueueSum ) / w.uiQueues : 0.0f, (unsigned long long)w.uiQueueMax,
	                      w.uiLatencies ? w.uiLatencySum / 1000.0f / w.uiLatencies : 0.0f, w.uiLatencyMax / 1000.0f,
	                      w.auiLatencyHist[ 0 ], w.auiLatencyHist[ 1 ], w.auiLatencyHist[ 2 ], w.auiLatencyHist[ 3 ], w.auiLatencyHist[ 4 ],
	                      w.auiLatencyHist[ 5 ], w.auiLatencyHist[ 6 ], (unsigned long long)w.uiPaceWaits, (unsigned long long)w.uiPaceLate,
	                      w.uiBacklogs ? TFLOAT( w.uiBacklogSum ) / w.uiBacklogs : 0.0f, (unsigned long long)w.uiBehind, (unsigned long long)w.uiDrains,
	                      s_uiHitches, s_uiHitchesSkipped, Switch_LogDroppedBytes() );
}
