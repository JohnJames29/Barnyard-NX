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
	fatalThrow( MAKERESULT( 345, 1 ) );
}
#endif

//-----------------------------------------------------------------------------
// Log
//-----------------------------------------------------------------------------
static bool            s_bLogStarted;
static pthread_mutex_t s_oLogMutex = PTHREAD_MUTEX_INITIALIZER;

void Switch_Log( const char* a_szString )
{
	pthread_mutex_lock( &s_oLogMutex );

	if ( !s_bLogStarted )
		mkdir( BNX_ROOT, 0777 );

	if ( FILE* pLogFile = fopen( BNX_ROOT "/Barnyard-NX.log", s_bLogStarted ? "a" : "w" ) )
	{
		s_bLogStarted = true;
		fputs( a_szString, pLogFile );
		fclose( pLogFile );
	}

#ifndef TOSHI_FINAL
	svcOutputDebugString( a_szString, strlen( a_szString ) );
	fputs( a_szString, stderr ); // nxlink
#endif

	pthread_mutex_unlock( &s_oLogMutex );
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
	return BNX_ROOT "/Save";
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
	snprintf( a_szBuffer, a_uiSize, "%s", BNX_ROOT "/Barnyard-NX.nro" );
	return DWORD( strlen( a_szBuffer ) );
}

DWORD GetTempPathA( DWORD a_uiSize, char* a_szBuffer )
{
	snprintf( a_szBuffer, a_uiSize, "%s", BNX_ROOT "/Temp/" );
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
