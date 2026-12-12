#pragma once
// Barnyard-NX: the few Win32 file functions TNativeFile_Switch.cpp (a copy of the Windows file system) uses,
// on top of POSIX file descriptors and directories. Only include it from TNativeFile_Switch.cpp.
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <string.h>
#include <stdint.h>
#include <atomic>

#define INVALID_HANDLE_VALUE     ( (void*)-1 )
#define INVALID_SET_FILE_POINTER ( (DWORD)-1 )
#define NO_ERROR                 0
#define FILE_BEGIN               0
#define FILE_CURRENT             1
#define FILE_END                 2
#define FILE_ATTRIBUTE_DIRECTORY 0x10
#define GENERIC_READ             0x80000000u
#define GENERIC_WRITE            0x40000000u
#define FILE_SHARE_READ          1
#define CREATE_ALWAYS            2
#define OPEN_EXISTING            3

using LPFILETIME = FILETIME*;

struct WIN32_FIND_DATAA
{
	DWORD dwFileAttributes;
	char  cFileName[ 260 ];
};

static inline int   Nx_Fd( void* a_hHandle ) { return int( intptr_t( a_hHandle ) ); }
static inline void* Nx_Handle( int a_iFd ) { return (void*)intptr_t( a_iFd ); }

static thread_local int s_iNxLastError;

// Diagnostics: descriptors open right now and the most at once (hardware file system limits)
static std::atomic<int> s_iNxOpenFiles{ 0 };
static std::atomic<int> s_iNxPeakOpenFiles{ 0 };

// Transient errors: retries of open() and read() so far (logged), and how often each is tried again
#define NX_IO_RETRIES 3
static std::atomic<int> Nx_iRetries{ 0 };

static inline DWORD Nx_GetLastError() { return DWORD( s_iNxLastError ); }

// The game builds paths with backslashes like on Windows, the Switch file system only takes '/'
struct Nx_Path
{
	char sz[ 512 ];

	explicit Nx_Path( const char* a_szPath )
	{
		strncpy( sz, a_szPath, sizeof( sz ) - 1 );
		sz[ sizeof( sz ) - 1 ] = '\0';
		for ( char* p = sz; *p; p++ )
			if ( *p == '\\' ) *p = '/';
	}
};

static inline void* Nx_CreateFileA( const char* a_szPath, DWORD a_uiAccess, DWORD, void*, DWORD a_uiDisposition, void*, void* )
{
	int iFlags = 0;
	if ( ( a_uiAccess & GENERIC_READ ) && ( a_uiAccess & GENERIC_WRITE ) ) iFlags = O_RDWR;
	else if ( a_uiAccess & GENERIC_WRITE ) iFlags = O_WRONLY;
	else iFlags = O_RDONLY;
	if ( a_uiDisposition == CREATE_ALWAYS ) iFlags |= O_CREAT | O_TRUNC;

	const Nx_Path oPath( a_szPath );
	int           iFd = open( oPath.sz, iFlags, 0666 );
	s_iNxLastError    = iFd < 0 ? errno : 0;

	// A missing file is an answer; any other error may be transient on the console's file system, so try again
	// a few times (each retry is logged by the caller through Nx_iRetries)
	for ( int i = 0; iFd < 0 && s_iNxLastError != ENOENT && s_iNxLastError != ENOTDIR && i < NX_IO_RETRIES; i++ )
	{
		Nx_iRetries++;
		usleep( 2000 );
		iFd            = open( oPath.sz, iFlags, 0666 );
		s_iNxLastError = iFd < 0 ? errno : 0;
	}

	if ( iFd >= 0 )
	{
		const int iOpen = ++s_iNxOpenFiles;
		int       iPeak = s_iNxPeakOpenFiles.load();
		while ( iOpen > iPeak && !s_iNxPeakOpenFiles.compare_exchange_weak( iPeak, iOpen ) ) {}
	}

	return Nx_Handle( iFd );
}

static inline BOOL Nx_ReadFile( void* a_hFile, void* a_pDst, DWORD a_uiSize, DWORD* a_pRead, void* )
{
	// Win32 ReadFile on a file returns everything up to the end of the file, and the engine takes a short read for
	// the end of the file; POSIX read() may return less, so read until the request is filled or the file ends
	DWORD uiTotal = 0;
	int   iTries  = 0;

	while ( uiTotal < a_uiSize )
	{
		const ssize_t iRead = read( Nx_Fd( a_hFile ), (char*)a_pDst + uiTotal, a_uiSize - uiTotal );

		if ( iRead < 0 )
		{
			s_iNxLastError = errno;

			if ( errno == EINTR || ( errno != EBADF && errno != EINVAL && iTries < NX_IO_RETRIES ) )
			{
				iTries++;
				Nx_iRetries++;
				usleep( 2000 );
				continue;
			}

			*a_pRead = uiTotal;
			return FALSE;
		}

		if ( iRead == 0 ) break;
		uiTotal += DWORD( iRead );
	}

	*a_pRead = uiTotal;
	return TRUE;
}

static inline BOOL Nx_WriteFile( void* a_hFile, const void* a_pSrc, DWORD a_uiSize, DWORD* a_pWritten, void* )
{
	ssize_t iWritten = write( Nx_Fd( a_hFile ), a_pSrc, a_uiSize );
	if ( iWritten < 0 ) { s_iNxLastError = errno; *a_pWritten = 0; return FALSE; }
	*a_pWritten = DWORD( iWritten );
	return TRUE;
}

static inline DWORD Nx_SetFilePointer( void* a_hFile, LONG a_iOffset, LONG*, DWORD a_uiMethod )
{
	const int   iWhence = a_uiMethod == FILE_BEGIN ? SEEK_SET : ( a_uiMethod == FILE_CURRENT ? SEEK_CUR : SEEK_END );
	const off_t iPos    = lseek( Nx_Fd( a_hFile ), off_t( a_iOffset ), iWhence );
	if ( iPos < 0 ) { s_iNxLastError = errno; return INVALID_SET_FILE_POINTER; }
	s_iNxLastError = 0;
	return DWORD( iPos );
}

static inline BOOL Nx_CloseHandle( void* a_hFile )
{
	if ( Nx_Fd( a_hFile ) < 0 ) return FALSE;
	--s_iNxOpenFiles;
	return close( Nx_Fd( a_hFile ) ) == 0;
}

static inline BOOL Nx_GetFileTime( void* a_hFile, LPFILETIME, LPFILETIME, LPFILETIME a_pLastWrite )
{
	struct stat oStat;
	if ( fstat( Nx_Fd( a_hFile ), &oStat ) != 0 ) return FALSE;
	// 100 ns intervals since 1601-01-01, like Windows
	const uint64_t uiTime        = ( uint64_t( oStat.st_mtime ) + 11644473600ull ) * 10000000ull;
	a_pLastWrite->dwLowDateTime  = DWORD( uiTime );
	a_pLastWrite->dwHighDateTime = DWORD( uiTime >> 32 );
	return TRUE;
}

static inline BOOL Nx_DeleteFileA( const char* a_szPath ) { return unlink( Nx_Path( a_szPath ).sz ) == 0; }

static inline BOOL Nx_CreateDirectoryA( const char* a_szPath, void* )
{
	return mkdir( Nx_Path( a_szPath ).sz, 0777 ) == 0 || errno == EEXIST;
}

struct Nx_FindHandle
{
	DIR* pDir;
	char szDir[ 512 ];
};

static inline BOOL Nx_FillFindData( Nx_FindHandle* a_pFind, WIN32_FIND_DATAA* a_pData )
{
	while ( dirent* pEntry = readdir( a_pFind->pDir ) )
	{
		if ( !strcmp( pEntry->d_name, "." ) || !strcmp( pEntry->d_name, ".." ) ) continue;

		strncpy( a_pData->cFileName, pEntry->d_name, sizeof( a_pData->cFileName ) - 1 );
		a_pData->cFileName[ sizeof( a_pData->cFileName ) - 1 ] = '\0';

		char szPath[ 800 ];
		snprintf( szPath, sizeof( szPath ), "%s/%s", a_pFind->szDir, pEntry->d_name );
		struct stat oStat;
		a_pData->dwFileAttributes = ( stat( szPath, &oStat ) == 0 && S_ISDIR( oStat.st_mode ) ) ? FILE_ATTRIBUTE_DIRECTORY : 0;
		return TRUE;
	}

	return FALSE;
}

// a_szPattern is "<dir>\*" or "<dir>/*"
static inline void* Nx_FindFirstFileA( const char* a_szPattern, WIN32_FIND_DATAA* a_pData )
{
	Nx_FindHandle* pFind = new Nx_FindHandle;
	strncpy( pFind->szDir, a_szPattern, sizeof( pFind->szDir ) - 1 );
	pFind->szDir[ sizeof( pFind->szDir ) - 1 ] = '\0';

	for ( char* p = pFind->szDir; *p; p++ )
		if ( *p == '\\' ) *p = '/';

	size_t uiLength = strlen( pFind->szDir );
	if ( uiLength && pFind->szDir[ uiLength - 1 ] == '*' ) pFind->szDir[ --uiLength ] = '\0';
	if ( uiLength > 1 && pFind->szDir[ uiLength - 1 ] == '/' ) pFind->szDir[ --uiLength ] = '\0';

	pFind->pDir = opendir( pFind->szDir );

	if ( !pFind->pDir || !Nx_FillFindData( pFind, a_pData ) )
	{
		if ( pFind->pDir ) closedir( pFind->pDir );
		delete pFind;
		return INVALID_HANDLE_VALUE;
	}

	return pFind;
}

static inline BOOL Nx_FindNextFileA( void* a_hFind, WIN32_FIND_DATAA* a_pData )
{
	Nx_FindHandle* pFind = (Nx_FindHandle*)a_hFind;
	if ( Nx_FillFindData( pFind, a_pData ) ) return TRUE;

	closedir( pFind->pDir );
	delete pFind;
	return FALSE;
}

#define GetLastError     Nx_GetLastError
#define CreateFileA      Nx_CreateFileA
#define ReadFile         Nx_ReadFile
#define WriteFile        Nx_WriteFile
#define SetFilePointer   Nx_SetFilePointer
#define CloseHandle      Nx_CloseHandle
#define GetFileTime      Nx_GetFileTime
#define DeleteFileA      Nx_DeleteFileA
#undef  CreateDirectoryA
#define CreateDirectoryA Nx_CreateDirectoryA
#define FindFirstFileA   Nx_FindFirstFileA
#define FindNextFileA    Nx_FindNextFileA
