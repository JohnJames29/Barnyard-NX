// Barnyard-NX: a sampling profiler for the main thread (deko3d.ini profile=1).
//
// A thread on another core pauses the main thread about once a millisecond, reads its program counter and link
// register (svcGetThreadContext3) and lets it run again. Every PROFILE_WINDOW_SAMPLES samples the counts are written
// to profile-NNN.txt in the data root as "pc lr count stage" lines (offsets into the executable, which is linked at 0,
// so aarch64-none-elf-addr2line -f -C -e Barnyard-NX.elf reads them directly), then cleared. The stage is the last
// frame mark the main thread passed (Switch_FrameMark, TSwitch.h), so the sample is in the stage after it; 16 is added
// when the stage had already lasted over 3 ms (a stall).
//
// The program counter gives the function the time is spent in (self time); the link register the caller of a leaf.
// It costs the main thread one pause a millisecond. Not for release measurements: for finding the hot spots.
#include "ToshiPCH.h"
#include "TSwitch.h"

#include <switch.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

namespace
{
constexpr TUINT32 PROFILE_TABLE_SIZE     = 1 << 15; // open addressing, power of two
constexpr TUINT32 PROFILE_WINDOW_SAMPLES = 15000;   // about 15 seconds

struct ProfileEntry
{
	TUINT32 uiPC; // offset into the executable, 0 = empty
	TUINT32 uiLR;
	TUINT32 uiCount;
	TUINT32 uiStage; // the frame stage last marked (TFramePacing_Switch.cpp) + 16 when it had lasted over 3 ms
};

ProfileEntry  s_aTable[ PROFILE_TABLE_SIZE ];
TUINT32       s_uiSamples  = 0;
TUINT32       s_uiFailures = 0;
TUINT32       s_uiWindow   = 0;
TUINT64       s_uiBase     = 0;
Handle        s_hTarget    = INVALID_HANDLE;
Thread        s_oThread;
volatile bool s_bRunning   = false;

void ProfileRecord( TUINT64 a_uiPC, TUINT64 a_uiLR, TUINT32 a_uiStage )
{
	// Outside the executable (libnx's own code is linked in, so this is the kernel or the heap): one bucket
	const TUINT32 uiPC = ( a_uiPC >= s_uiBase && a_uiPC - s_uiBase < 0xFFFFFFFFull ) ? TUINT32( a_uiPC - s_uiBase ) : 1;
	const TUINT32 uiLR = ( a_uiLR >= s_uiBase && a_uiLR - s_uiBase < 0xFFFFFFFFull ) ? TUINT32( a_uiLR - s_uiBase ) : 1;

	TUINT32 i = ( ( uiPC * 2654435761u ) ^ ( uiLR * 40503u ) ^ ( a_uiStage * 97u ) ) & ( PROFILE_TABLE_SIZE - 1 );
	for ( TUINT32 n = 0; n < PROFILE_TABLE_SIZE; n++, i = ( i + 1 ) & ( PROFILE_TABLE_SIZE - 1 ) )
	{
		ProfileEntry& e = s_aTable[ i ];
		if ( e.uiPC == uiPC && e.uiLR == uiLR && e.uiStage == a_uiStage ) { e.uiCount++; return; }
		if ( e.uiPC == 0 ) { e = { uiPC, uiLR, 1, a_uiStage }; return; }
	}
}

void ProfileDump()
{
	char szPath[ 256 ];
	snprintf( szPath, sizeof( szPath ), "%s/profile-%03u.txt", Switch_GetWriteRoot(), s_uiWindow++ );

	if ( FILE* pFile = fopen( szPath, "w" ) )
	{
		fprintf( pFile, "# samples %u, failed %u\n", s_uiSamples, s_uiFailures );
		for ( TUINT32 i = 0; i < PROFILE_TABLE_SIZE; i++ )
			if ( s_aTable[ i ].uiPC ) fprintf( pFile, "%x %x %u %u\n", s_aTable[ i ].uiPC, s_aTable[ i ].uiLR, s_aTable[ i ].uiCount, s_aTable[ i ].uiStage );
		fclose( pFile );
	}

	Switch_LogDiagnostic( "profile", "Wrote %s: %u samples, %u failed\n", szPath, s_uiSamples, s_uiFailures );
	memset( s_aTable, 0, sizeof( s_aTable ) );
	s_uiSamples  = 0;
	s_uiFailures = 0;
}

void ProfileThread( void* )
{
	TUINT32 uiJitter = 12345;

	while ( s_bRunning )
	{
		// About 1 ms, jittered so the samples don't lock onto the frame
		uiJitter = uiJitter * 1103515245u + 12345u;
		svcSleepThread( 800000 + ( uiJitter >> 16 ) % 400000 );

		if ( R_FAILED( svcSetThreadActivity( s_hTarget, ThreadActivity_Paused ) ) )
		{
			s_uiFailures++;
			continue;
		}

		ThreadContext oContext;
		const Result  rc = svcGetThreadContext3( &oContext, s_hTarget );
		svcSetThreadActivity( s_hTarget, ThreadActivity_Runnable );

		if ( R_FAILED( rc ) )
		{
			s_uiFailures++;
			continue;
		}

		TUINT64       uiStageStart;
		const TUINT32 uiStage = TUINT32( Switch_FrameCurrentStage( &uiStageStart ) );
		const TBOOL   bLong   = armTicksToNs( armGetSystemTick() - uiStageStart ) > 3000000;
		ProfileRecord( oContext.pc.x, oContext.lr, uiStage + ( bLong ? 16 : 0 ) );
		if ( ++s_uiSamples >= PROFILE_WINDOW_SAMPLES ) ProfileDump();
	}
}
} // namespace

// Starts sampling the calling thread
void Switch_ProfilerStart()
{
	if ( s_bRunning ) return;

	MemoryInfo oInfo;
	u32        uiPage;
	if ( R_FAILED( svcQueryMemory( &oInfo, &uiPage, TUINT64( &Switch_ProfilerStart ) ) ) ) return;
	s_uiBase = oInfo.addr; // the executable's code segment starts at its load address

	s_hTarget  = threadGetCurHandle();
	s_bRunning = true;

	// Above the main thread's priority, on a core the main thread doesn't run on
	if ( R_FAILED( threadCreate( &s_oThread, ProfileThread, TNULL, TNULL, 0x8000, 0x20, 2 ) ) || R_FAILED( threadStart( &s_oThread ) ) )
	{
		s_bRunning = false;
		Switch_LogDiagnostic( "profile", "Could not start the profiler thread\n" );
		return;
	}

	Switch_LogDiagnostic( "profile", "Sampling the main thread, executable at 0x%llx\n", (unsigned long long)s_uiBase );
}
