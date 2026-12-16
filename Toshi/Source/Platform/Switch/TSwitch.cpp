// Barnyard-NX: Switch platform glue: log, paths, the Win32 functions the shared code calls, futexes, TPtr32 base.
#include "ToshiPCH.h"
#include "TSwitch.h"
#include "Platform/WASM/TPosixHooks.h"
#include "Platform/WASM/Compat/io.h"
#include "Platform/WASM/Compat/direct.h"

#include <switch.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <pthread.h>

#define BNX_ROOT "sdmc:/switch/Barnyard-NX"

// Where the build writes: saves, the log, deko3d.ini, graphics.ini, benchmark files and temporary files. A
// development build (CMake BNX_DEV_ROOT) writes only to its own folder and still reads the game's data from BNX_ROOT,
// so it never touches the installed release's saves and settings
#ifdef BNX_DEV_ROOT
#  define BNX_WRITE_ROOT BNX_DEV_ROOT
#else
#  define BNX_WRITE_ROOT BNX_ROOT
#endif

//-----------------------------------------------------------------------------
// TPtr32: a 4 GiB window that holds the executable and the heap
//-----------------------------------------------------------------------------
#if UINTPTR_MAX != 0xFFFFFFFFu
uintptr_t g_uiTPtr32Base;

void TPtr32_SetBase( uintptr_t a_uiBase )
{
	g_uiTPtr32Base = a_uiBase;
}

// The origin of TFuncPtr32 offsets, never used as a function pointer itself
[[gnu::noinline, gnu::used]] void TFuncPtr32_Anchor()
{
	__asm__ volatile( "" );
}

void TPtr32_OutOfRange( const void* a_pPointer )
{
	char szMessage[ 128 ];
	snprintf( szMessage, sizeof( szMessage ), "TPtr32: %p is outside of the 4 GiB window at %p\n", a_pPointer, (void*)g_uiTPtr32Base );
	Switch_Log( szMessage );
	Switch_LogFlush();
	fatalThrow( MAKERESULT( 345, 1 ) );
}
#endif

//-----------------------------------------------------------------------------
// Log and other appended files: written by a low-priority thread
//-----------------------------------------------------------------------------
// Opening, appending to and closing a file on the SD card took the calling thread 30-50 ms on the console: the periodic
// statistics lines made a 50-70 ms frame every 10 seconds (2026-12-15). The callers copy their text into a ring; a
// writer thread on core 2 appends it to the files about every 100 ms, opening and closing each file around a batch so
// that it can be read while the game runs. Switch_LogFlush writes everything at once from the calling thread (fatal
// errors, exit).
static constexpr uint32_t LOG_RING_SIZE  = 1024 * 1024;
static constexpr uint32_t LOG_MAX_FILES  = 8;
static constexpr uint64_t LOG_BATCH_NS   = 100000000;

struct LOGRECORD
{
	uint16_t uiFile;
	uint16_t uiTruncate;
	uint32_t uiLength;
};

static char            s_acLogRing[ LOG_RING_SIZE ];
static uint64_t        s_uiLogHead;    // bytes written into the ring so far
static uint64_t        s_uiLogTail;    // bytes taken out of it
static uint64_t        s_uiLogDropped; // bytes of records that did not fit
static const char*     s_aszLogFiles[ LOG_MAX_FILES ] = { BNX_WRITE_ROOT "/Barnyard-NX.log" };
static uint32_t        s_uiLogFiles = 1;
static bool            s_bLogStarted;  // the log file was truncated (its first record)
static bool            s_bLogThread;
static Mutex           s_oLogMutex;    // the ring
static Mutex           s_oLogFileMutex; // the files (the writer's batch, a flush)
static CondVar         s_oLogCondVar;
static Thread          s_oLogThread;
static char            s_acLogBatch[ 256 * 1024 ];

static void LogCopyOut( uint64_t a_uiFrom, void* a_pTo, uint32_t a_uiSize )
{
	const uint32_t uiStart = uint32_t( a_uiFrom % LOG_RING_SIZE );
	const uint32_t uiFirst = a_uiSize < LOG_RING_SIZE - uiStart ? a_uiSize : LOG_RING_SIZE - uiStart;
	memcpy( a_pTo, s_acLogRing + uiStart, uiFirst );
	memcpy( (char*)a_pTo + uiFirst, s_acLogRing, a_uiSize - uiFirst );
}

static void LogCopyIn( uint64_t a_uiTo, const void* a_pFrom, uint32_t a_uiSize )
{
	const uint32_t uiStart = uint32_t( a_uiTo % LOG_RING_SIZE );
	const uint32_t uiFirst = a_uiSize < LOG_RING_SIZE - uiStart ? a_uiSize : LOG_RING_SIZE - uiStart;
	memcpy( s_acLogRing + uiStart, a_pFrom, uiFirst );
	memcpy( s_acLogRing, (const char*)a_pFrom + uiFirst, a_uiSize - uiFirst );
}

// Writes the records in the ring, with s_oLogFileMutex held: as many whole records as fit the batch buffer at a time
static void LogWritePending()
{
	FILE* apFiles[ LOG_MAX_FILES ] = {};

	for ( ;; )
	{
		uint32_t uiBatch = 0;
		mutexLock( &s_oLogMutex );
		while ( s_uiLogTail != s_uiLogHead )
		{
			LOGRECORD oRecord;
			LogCopyOut( s_uiLogTail, &oRecord, sizeof( oRecord ) );
			const uint32_t uiSize = sizeof( oRecord ) + oRecord.uiLength;
			if ( uiBatch + uiSize > sizeof( s_acLogBatch ) && uiBatch ) break;
			if ( uiSize <= sizeof( s_acLogBatch ) )
			{
				LogCopyOut( s_uiLogTail, s_acLogBatch + uiBatch, uiSize );
				uiBatch += uiSize;
			}
			s_uiLogTail += uiSize;
		}
		mutexUnlock( &s_oLogMutex );

		if ( !uiBatch ) break;

		for ( uint32_t uiAt = 0; uiAt < uiBatch; )
		{
			LOGRECORD oRecord;
			memcpy( &oRecord, s_acLogBatch + uiAt, sizeof( oRecord ) );
			const char* pText = s_acLogBatch + uiAt + sizeof( oRecord );
			uiAt += sizeof( oRecord ) + oRecord.uiLength;

			FILE*& rFile = apFiles[ oRecord.uiFile ];
			if ( oRecord.uiTruncate )
			{
				if ( rFile ) fclose( rFile );
				rFile = fopen( s_aszLogFiles[ oRecord.uiFile ], "w" );
			}
			else if ( !rFile )
				rFile = fopen( s_aszLogFiles[ oRecord.uiFile ], "a" );

			if ( rFile ) fwrite( pText, 1, oRecord.uiLength, rFile );

#ifndef TOSHI_FINAL
			if ( oRecord.uiFile == 0 )
			{
				svcOutputDebugString( pText, oRecord.uiLength );
				fwrite( pText, 1, oRecord.uiLength, stderr ); // nxlink
			}
#endif
		}
	}

	for ( FILE* pFile : apFiles )
		if ( pFile ) fclose( pFile );
}

static void LogThread( void* )
{
	for ( ;; )
	{
		mutexLock( &s_oLogMutex );
		while ( s_uiLogTail == s_uiLogHead )
			condvarWait( &s_oLogCondVar, &s_oLogMutex );
		mutexUnlock( &s_oLogMutex );

		// Let a batch gather: a frame's lines, a few seconds of benchmark rows
		svcSleepThread( LOG_BATCH_NS );

		mutexLock( &s_oLogFileMutex );
		LogWritePending();
		mutexUnlock( &s_oLogFileMutex );
	}
}

static void LogPush( uint32_t a_uiFile, bool a_bTruncate, const char* a_pData, uint32_t a_uiLength )
{
	mutexLock( &s_oLogMutex );

	// The log starts empty at each launch
	if ( a_uiFile == 0 && !s_bLogStarted )
	{
		s_bLogStarted = true;
		a_bTruncate   = true;
	}

	const LOGRECORD oRecord = { uint16_t( a_uiFile ), uint16_t( a_bTruncate ), a_uiLength };
	const uint32_t  uiSize  = sizeof( oRecord ) + a_uiLength;

	if ( !s_bLogThread )
	{
		s_bLogThread = true;
		mkdir( BNX_WRITE_ROOT, 0777 );
		// Priority 0x3B (below the game's threads), core 2
		if ( R_SUCCEEDED( threadCreate( &s_oLogThread, LogThread, NULL, NULL, 0x4000, 0x3B, 2 ) ) )
			threadStart( &s_oLogThread );
		atexit( Switch_LogFlush );
	}

	if ( s_uiLogHead + uiSize - s_uiLogTail <= LOG_RING_SIZE )
	{
		LogCopyIn( s_uiLogHead, &oRecord, sizeof( oRecord ) );
		LogCopyIn( s_uiLogHead + sizeof( oRecord ), a_pData, a_uiLength );
		s_uiLogHead += uiSize;
		condvarWakeOne( &s_oLogCondVar );
	}
	else
		s_uiLogDropped += uiSize;

	mutexUnlock( &s_oLogMutex );
}

void Switch_Log( const char* a_szString )
{
	LogPush( 0, false, a_szString, uint32_t( strlen( a_szString ) ) );
}

void Switch_LogFlush()
{
	mutexLock( &s_oLogFileMutex );
	LogWritePending();
	mutexUnlock( &s_oLogFileMutex );
}

unsigned long long Switch_LogDroppedBytes()
{
	return s_uiLogDropped;
}

int Switch_FileOpenAsync( const char* a_szPath )
{
	mutexLock( &s_oLogMutex );
	const int iFile = s_uiLogFiles < LOG_MAX_FILES ? int( s_uiLogFiles++ ) : -1;
	if ( iFile >= 0 ) s_aszLogFiles[ iFile ] = strdup( a_szPath );
	mutexUnlock( &s_oLogMutex );

	if ( iFile >= 0 ) LogPush( uint32_t( iFile ), true, "", 0 );
	return iFile;
}

void Switch_FileAppendAsync( int a_iFile, const char* a_pData, unsigned int a_uiLength )
{
	if ( a_iFile > 0 ) LogPush( uint32_t( a_iFile ), false, a_pData, a_uiLength );
}

void Switch_LogDiagnostic( const char* a_szLevel, const char* a_szFormat, ... )
{
	char szMessage[ 1024 ];
	const int iPrefixLength = snprintf( szMessage, sizeof( szMessage ), "[%s] ", a_szLevel );
	va_list args;
	va_start( args, a_szFormat );
	vsnprintf( szMessage + iPrefixLength, sizeof( szMessage ) - iPrefixLength, a_szFormat, args );
	va_end( args );
	Switch_Log( szMessage );
}

// The game opens its files relative to the working directory, like on Windows where that is the
// game folder. libnx sets it to the folder of the NRO only when the loader passes argv[0], which
// Ryujinx and some loaders do not, so set it here. Runs after libnx has mounted sdmc.
__attribute__(( constructor )) static void Switch_SetWorkingDirectory()
{
	mkdir( BNX_ROOT, 0777 );
	chdir( BNX_ROOT );
}

const char* Switch_GetDataRoot()
{
	return BNX_ROOT;
}

const char* Switch_GetSaveRoot()
{
	mkdir( BNX_WRITE_ROOT, 0777 );
	return BNX_WRITE_ROOT "/Save";
}

const char* Switch_GetWriteRoot()
{
	mkdir( BNX_WRITE_ROOT, 0777 );
	return BNX_WRITE_ROOT;
}

unsigned long long Switch_GetTick()
{
	return armGetSystemTick();
}

#ifndef BNX_DEKO3D
void Switch_GpuMark( const char* )
{
}
#endif

int Switch_GetIniInt( const char* a_szKey, int a_iDefault )
{
#ifndef TOSHI_FINAL
	FILE* pFile = fopen( BNX_WRITE_ROOT "/deko3d.ini", "r" );
	if ( !pFile ) return a_iDefault;

	const size_t uiKeyLen = strlen( a_szKey );
	int          iValue   = a_iDefault;
	char         szLine[ 128 ];
	while ( fgets( szLine, sizeof( szLine ), pFile ) )
	{
		if ( !strncmp( szLine, a_szKey, uiKeyLen ) && szLine[ uiKeyLen ] == '=' )
		{
			iValue = atoi( szLine + uiKeyLen + 1 );
			break;
		}
	}

	fclose( pFile );
	return iValue;
#else
	return a_iDefault;
#endif
}

//-----------------------------------------------------------------------------
// Applet
//-----------------------------------------------------------------------------
bool Switch_PumpApplet()
{
	return appletMainLoop();
}

bool Switch_IsFocused()
{
	return appletGetFocusState() == AppletFocusState_InFocus;
}

//-----------------------------------------------------------------------------
// Futexes of T2Atomic32
//-----------------------------------------------------------------------------
void Posix_FutexWait( volatile TINT32* a_pAddress, TINT32 a_iValue )
{
	svcWaitForAddress( (void*)a_pAddress, ArbitrationType_WaitIfEqual, a_iValue, -1 );
}

void Posix_FutexWake( volatile TINT32* a_pAddress )
{
	svcSignalToAddress( (void*)a_pAddress, SignalType_Signal, 0, 1 );
}

//-----------------------------------------------------------------------------
// Win32 functions of Platform/WASM/TTypes_WASM.h
//-----------------------------------------------------------------------------
void OutputDebugStringA( const char* a_szString )
{
#ifndef TOSHI_FINAL
	Switch_Log( a_szString );
#endif
}

const char* GetCommandLineA()
{
	return "Barnyard-NX";
}

DWORD GetTickCount()
{
	return DWORD( armTicksToNs( armGetSystemTick() ) / 1000000 );
}

void Sleep( DWORD a_uiMilliseconds )
{
	svcSleepThread( s64( a_uiMilliseconds ) * 1000000 );
}

BOOL QueryPerformanceCounter( LARGE_INTEGER* a_pCounter )
{
	a_pCounter->QuadPart = (long long)armGetSystemTick();
	return TRUE;
}

BOOL QueryPerformanceFrequency( LARGE_INTEGER* a_pFrequency )
{
	a_pFrequency->QuadPart = (long long)armGetSystemTickFreq();
	return TRUE;
}

DWORD GetModuleFileNameA( HMODULE a_hModule, char* a_szBuffer, DWORD a_uiSize )
{
	// The save folder and the config are found next to the executable
	snprintf( a_szBuffer, a_uiSize, "%s", BNX_WRITE_ROOT "/Barnyard-NX.nro" );
	return DWORD( strlen( a_szBuffer ) );
}

DWORD GetTempPathA( DWORD a_uiSize, char* a_szBuffer )
{
	snprintf( a_szBuffer, a_uiSize, "%s", BNX_WRITE_ROOT "/Temp/" );
	return DWORD( strlen( a_szBuffer ) );
}

int MessageBoxA( HWND a_hWnd, const char* a_szText, const char* a_szCaption, UINT a_uiType )
{
	char szMessage[ 512 ];
	snprintf( szMessage, sizeof( szMessage ), "[%s] %s\n", a_szCaption ? a_szCaption : "", a_szText ? a_szText : "" );
	Switch_Log( szMessage );
	return 1;
}

void GetSystemTimeAsFileTime( FILETIME* a_pTime )
{
	const uint64_t uiTime   = ( uint64_t( time( NULL ) ) + 11644473600ull ) * 10000000ull;
	a_pTime->dwLowDateTime  = DWORD( uiTime );
	a_pTime->dwHighDateTime = DWORD( uiTime >> 32 );
}

static void Switch_FixPath( const char* a_szPath, char* a_szOut, size_t a_uiSize )
{
	size_t i = 0;
	for ( ; a_szPath[ i ] && i + 1 < a_uiSize; i++ )
		a_szOut[ i ] = a_szPath[ i ] == 92 ? 47 : a_szPath[ i ]; // backslash to slash
	a_szOut[ i ] = '\0';
}

intptr_t _findfirst( const char* a_szPath, _finddata_t* a_pData )
{
	char szPath[ 512 ];
	Switch_FixPath( a_szPath, szPath, sizeof( szPath ) );

	struct stat oStat;
	if ( stat( szPath, &oStat ) != 0 )
		return -1;

	a_pData->attrib = S_ISDIR( oStat.st_mode ) ? _A_SUBDIR : 0;
	a_pData->size   = long( oStat.st_size );
	return 1;
}

int _findclose( intptr_t a_hFind )
{
	return 0;
}

int _mkdir( const char* a_szPath )
{
	char szPath[ 512 ];
	Switch_FixPath( a_szPath, szPath, sizeof( szPath ) );
	return mkdir( szPath, 0777 );
}

unsigned long GetCurrentThreadId()
{
	return (unsigned long)threadGetCurHandle();
}

unsigned long long TStringHelper_WASM::GetTimestamp()
{
	return (unsigned long long)armGetSystemTick();
}
