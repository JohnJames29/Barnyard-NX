#include "pch.h"

#include <fmod/fmod.h>

#include <File/TFile.h>
#ifdef __EMSCRIPTEN__
#  include <Platform/WASM/TNativeFile_WASM.h>
#endif

#include "Platform/WASM/Movie/AMovieVoice_WASM.h"

#ifdef __EMSCRIPTEN__
#  include <emscripten.h>
#else
#  include "Platform/WASM/AEmscriptenShim.h"
#endif
#include <pthread.h>
#include <unistd.h>
#include <math.h>
#include <string.h>

//-----------------------------------------------------------------------------
// Enables memory debugging.
// Note: Should be the last include!
//-----------------------------------------------------------------------------
#include <Core/TMemoryDebugOn.h>

TOSHI_NAMESPACE_USING

// There's no FMOD 3 for the web: this plays the game's FSB3 banks with the same calls. A thread mixes into
// a ring buffer the page's AudioWorklet reads, and the time keeps going when the page can't play sound yet.

static constexpr TINT   MIX_RATE     = 44100;
static constexpr TINT   MIX_CHUNK    = 512;
static constexpr TINT   RING_FRAMES  = 8192;
static constexpr TINT   MAX_CHANNELS = 64;
static constexpr TINT   MAX_VOICES   = 4;
static constexpr TINT   BLOCK_FRAMES = 64;
static constexpr TINT   BLOCK_BYTES  = 0x24;
static constexpr TUINT8 FSB_BASICHEADERS = 2;

static constexpr TINT AHEAD_FRAMES     = 2048;
static constexpr TINT MAX_AHEAD_FRAMES = 6144;

static volatile int s_iAheadFrames = AHEAD_FRAMES;

extern "C" EMSCRIPTEN_KEEPALIVE int WASM_GetAudioLead()
{
	return s_iAheadFrames;
}

extern "C" EMSCRIPTEN_KEEPALIVE void WASM_SetAudioLead( int a_iFrames )
{
	s_iAheadFrames = a_iFrames < AHEAD_FRAMES ? AHEAD_FRAMES : ( a_iFrames > MAX_AHEAD_FRAMES ? MAX_AHEAD_FRAMES : a_iFrames );
}

static TFLOAT       s_afRing[ RING_FRAMES * 2 ];
static volatile int s_iRingWrite;
static volatile int s_iRingRead = -1; // where the page's audio worklet plays

extern "C" EMSCRIPTEN_KEEPALIVE float* WASM_GetAudioRing()
{
	return s_afRing;
}

extern "C" EMSCRIPTEN_KEEPALIVE volatile int* WASM_GetAudioWrite()
{
	return &s_iRingWrite;
}

extern "C" EMSCRIPTEN_KEEPALIVE volatile int* WASM_GetAudioRead()
{
	return &s_iRingRead;
}

static volatile float s_fWorstStartMs;

// Mixed chunks in which a stream had to wait for its file, shown by the page's stats
static volatile int s_iStreamWaits;

extern "C" EMSCRIPTEN_KEEPALIVE int WASM_GetAudioStreamWaits()
{
	return s_iStreamWaits;
}

extern "C" EMSCRIPTEN_KEEPALIVE float WASM_GetAudioWorstStart()
{
	return s_fWorstStartMs;
}

struct SampleInfo
{
	TCHAR   szName[ 32 ];
	TUINT32 uiLength;
	TUINT32 uiCompressed;
	TUINT32 uiLoopStart;
	TUINT32 uiLoopEnd;
	TUINT32 uiMode;
	TINT    iFrequency;
	TINT    iVolume;
	TINT    iPan;
	TINT    iPriority;
	TINT    iChannels;
	TFLOAT  fMinDistance;
	TFLOAT  fMaxDistance;
	TUINT32 uiOffset;
};

struct FMUSIC_MODULE;

struct FSOUND_SAMPLE
{
	SampleInfo     oInfo;
	TUINT32        uiMode;
	FMUSIC_MODULE* pOwner;
	const TUINT8*  pData;
	TINT16*        pDecoded; // interleaved, on the first play
};

struct FMUSIC_MODULE
{
	TUINT8*        pBytes;
	TINT           iNumSamples;
	FSOUND_SAMPLE* pSamples;
};

struct FSOUND_STREAM
{
	TCHAR       szPath[ 256 ];
	TUINT8*     pMemory;
	TUINT32     uiBase;
	SampleInfo* pSubs;
	TINT        iNumSubs;
	TINT        iSub;
	TUINT32     uiMode;
	TINT        iChannel;
	TINT        iGeneration;
	TUINT32     uiTimeMs;
	TFile*      pFile;
	TINT        iCachedBlock;
	TBOOL       bWaiting; // its data is still loading, the mixer holds its position
	TINT16      aiBlock[ BLOCK_FRAMES * 4 ];
#ifdef TOSHI_SKU_SWITCH
	struct STREAMREADAHEAD* pReadAhead; // the stream's data, read from the card ahead of the mixer (Switch)
#endif

	// What FSOUND_GetCurrentSample answers for a stream: captions are found by the name of the line
	FSOUND_SAMPLE oCurrentSample;
};

struct Channel
{
	TINT           iGeneration;
	FSOUND_SAMPLE* pSample;
	FSOUND_STREAM* pStream;
	const SampleInfo* pInfo;
	TBOOL          bReserved;
	TBOOL          bPaused;
	TBOOL          b3D;
	TBOOL          bBackwards;
	TUINT32        uiLoop;
	TINT           iNumVoices;
	TINT           aiVolumes[ MAX_VOICES ];
	TINT           aiPans[ MAX_VOICES ];
	TINT           iFrequency;
	TINT           iPriority;
	double         dPosition;
	TFLOAT         afPosition[ 3 ];
	TFLOAT         fMinDistance;
	TFLOAT         fMaxDistance;
	double         dRequested; // when the game asked for it to play, until the mixer starts it
};

static Channel         s_aChannels[ MAX_CHANNELS ];
static TINT            s_iNextGeneration = 1;
static pthread_mutex_t s_oMutex          = PTHREAD_MUTEX_INITIALIZER;
static pthread_t       s_oMixThread;
static TBOOL           s_bMixing;
static TFLOAT          s_afListener[ 3 ];
static TFLOAT          s_afRight[ 3 ] = { 1.0f, 0.0f, 0.0f };
static TUINT8          s_aOutputHandle[ 16 ];

#ifdef TOSHI_SKU_SWITCH
#  include <switch.h>
#  include <atomic>
#  include "Platform/Switch/TSwitch.h"
#endif

#if defined( TOSHI_SKU_SWITCH ) && !defined( TOSHI_FINAL )
// Barnyard-NX: waits and reads of the sound code that took longer than a few milliseconds go to the log, with the
// address they were made from (the console stalls of the game thread, 2026-12-16)
static TUINT64 AudioTick() { return armGetSystemTick(); }

static void AudioSlow( const char* a_szWhat, TUINT64 a_uiStart, const void* a_pFrom, const char* a_szName )
{
	const TUINT64 uiUs = armTicksToNs( armGetSystemTick() - a_uiStart ) / 1000;
	if ( uiUs < 3000 ) return;
	char szLine[ 256 ];
	snprintf( szLine, sizeof( szLine ), "[audio] %s %.1f ms from %p%s%s\n", a_szWhat, uiUs / 1000.0f, a_pFrom, a_szName ? " " : "", a_szName ? a_szName : "" );
	Switch_Log( szLine );
}
#  define AUDIO_TIMED_BEGIN() const TUINT64 uiAudioStart = AudioTick()
#  define AUDIO_TIMED_END( WHAT, NAME ) AudioSlow( WHAT, uiAudioStart, __builtin_return_address( 0 ), NAME )
#else
#  define AUDIO_TIMED_BEGIN()
#  define AUDIO_TIMED_END( WHAT, NAME )
#endif

class ScopedAudioLock
{
public:
	__attribute__( ( noinline ) ) ScopedAudioLock()
	{
		AUDIO_TIMED_BEGIN();
		pthread_mutex_lock( &s_oMutex );
		AUDIO_TIMED_END( "lock wait", TNULL );
	}
	~ScopedAudioLock() { pthread_mutex_unlock( &s_oMutex ); }
};

//-----------------------------------------------------------------------------
// FSB3
//-----------------------------------------------------------------------------

static TUINT32 Read32( const TUINT8* a_pData ) { TUINT32 uiValue; memcpy( &uiValue, a_pData, 4 ); return uiValue; }
static TUINT16 Read16( const TUINT8* a_pData ) { TUINT16 uiValue; memcpy( &uiValue, a_pData, 2 ); return uiValue; }

// The sample headers, the offsets are from the start of the bank
static TINT ParseFSB( const TUINT8* a_pData, TUINT32 a_uiSize, SampleInfo** a_ppOutInfos )
{
	if ( a_uiSize < 24 || memcmp( a_pData, "FSB3", 4 ) != 0 )
		return 0;

	const TINT    iNumSamples = TINT( Read32( a_pData + 4 ) );
	const TUINT32 uiHeaders   = Read32( a_pData + 8 );
	const TUINT32 uiBankMode  = Read32( a_pData + 20 );

	SampleInfo* pInfos = TSTATICCAST( SampleInfo, TMalloc( sizeof( SampleInfo ) * iNumSamples ) );
	TUINT32     uiPos  = 24;

	for ( TINT i = 0; i < iNumSamples; i++ )
	{
		SampleInfo& rInfo = pInfos[ i ];

		if ( i > 0 && ( uiBankMode & FSB_BASICHEADERS ) )
		{
			rInfo              = pInfos[ 0 ];
			rInfo.uiLength     = Read32( a_pData + uiPos );
			rInfo.uiCompressed = Read32( a_pData + uiPos + 4 );
			uiPos += 8;
			continue;
		}

		const TUINT8* pHeader = a_pData + uiPos;
		const TUINT16 uiSize  = Read16( pHeader );

		TUtil::MemCopy( rInfo.szName, pHeader + 2, 30 );
		rInfo.szName[ 30 ] = '\0';
		rInfo.uiLength     = Read32( pHeader + 32 );
		rInfo.uiCompressed = Read32( pHeader + 36 );
		rInfo.uiLoopStart  = Read32( pHeader + 40 );
		rInfo.uiLoopEnd    = Read32( pHeader + 44 );
		rInfo.uiMode       = Read32( pHeader + 48 );
		rInfo.iFrequency   = TINT( Read32( pHeader + 52 ) );
		rInfo.iVolume      = Read16( pHeader + 56 );
		rInfo.iPan         = TINT16( Read16( pHeader + 58 ) );
		rInfo.iPriority    = Read16( pHeader + 60 );
		rInfo.iChannels    = TMath::Max( TINT( Read16( pHeader + 62 ) ), 1 );

		TUINT32 uiMin = 0, uiMax = 0;

		if ( uiSize >= 72 )
		{
			uiMin = Read32( pHeader + 64 );
			uiMax = Read32( pHeader + 68 );
			memcpy( &rInfo.fMinDistance, &uiMin, 4 );
			memcpy( &rInfo.fMaxDistance, &uiMax, 4 );
		}
		else
		{
			rInfo.fMinDistance = 1.0f;
			rInfo.fMaxDistance = 1000000.0f;
		}

		uiPos += uiSize;
	}

	TUINT32 uiOffset = 24 + uiHeaders;

	for ( TINT i = 0; i < iNumSamples; i++ )
	{
		pInfos[ i ].uiOffset = uiOffset;
		uiOffset += pInfos[ i ].uiCompressed;
	}

	*a_ppOutInfos = pInfos;
	return iNumSamples;
}

static const TINT16 s_aImaSteps[ 89 ] = {
	7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143,
	157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552,
	1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487,
	12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767
};

static const TINT8 s_aImaIndex[ 8 ] = { -1, -1, -1, -1, 2, 4, 6, 8 };

// One block of Xbox style IMA ADPCM: multichannel samples keep their headers split and their data in 2 byte groups
static void DecodeImaBlock( const SampleInfo& a_rInfo, const TUINT8* a_pBlock, TINT16* a_pOut )
{
	const TINT  iChannels = a_rInfo.iChannels;
	const TBOOL bMulti    = ( a_rInfo.uiMode & FSOUND_MULTICHANNEL ) != 0 || iChannels > 2;
	const TUINT8* pData   = a_pBlock + 4 * iChannels;

	for ( TINT c = 0; c < iChannels; c++ )
	{
		const TINT iHeader = bMulti ? 2 * c : 4 * c;
		const TINT iStep   = bMulti ? 2 * iChannels + 2 * c : iHeader + 2;

		TINT iPrediction = TINT16( Read16( a_pBlock + iHeader ) );
		TINT iIndex      = TMath::Min( TINT( a_pBlock[ iStep ] ), 88 );

		a_pOut[ c ] = TINT16( iPrediction );

		for ( TINT i = 1; i < BLOCK_FRAMES; i++ )
		{
			const TINT k = i - 1;

			const TINT iAt = bMulti ?
			    ( k >> 2 ) * 2 * iChannels + 2 * c + ( ( k & 3 ) >> 1 ) :
			    ( k >> 3 ) * 4 * iChannels + 4 * c + ( ( k & 7 ) >> 1 );

			const TINT iNibble = ( pData[ iAt ] >> ( ( k & 1 ) << 2 ) ) & 15;
			const TINT iSize   = s_aImaSteps[ iIndex ];

			TINT iDiff = iSize >> 3;
			if ( iNibble & 1 ) iDiff += iSize >> 2;
			if ( iNibble & 2 ) iDiff += iSize >> 1;
			if ( iNibble & 4 ) iDiff += iSize;

			iPrediction = ( iNibble & 8 ) ? TMath::Max( iPrediction - iDiff, -32768 ) : TMath::Min( iPrediction + iDiff, 32767 );
			iIndex      = TMath::Max( 0, TMath::Min( 88, iIndex + s_aImaIndex[ iNibble & 7 ] ) );

			a_pOut[ i * iChannels + c ] = TINT16( iPrediction );
		}
	}
}

static void GetLoopRange( const SampleInfo& a_rInfo, double& a_rdStart, double& a_rdEnd )
{
	const TUINT32 uiEnd = ( a_rInfo.uiLoopEnd > a_rInfo.uiLoopStart && a_rInfo.uiLoopEnd < a_rInfo.uiLength ) ? a_rInfo.uiLoopEnd + 1 : a_rInfo.uiLength;

	a_rdStart = TMath::Min( a_rInfo.uiLoopStart, uiEnd > 0 ? uiEnd - 1 : 0 );
	a_rdEnd   = uiEnd;
}

static TINT16* DecodeSampleData( const FSOUND_SAMPLE* a_pSample )
{
	const SampleInfo& rInfo     = a_pSample->oInfo;
	const TINT        iChannels = rInfo.iChannels;

	TINT16* pDecoded = TSTATICCAST( TINT16, TMalloc( rInfo.uiLength * iChannels * sizeof( TINT16 ) + BLOCK_FRAMES * iChannels * sizeof( TINT16 ) ) );

	if ( rInfo.uiMode & FSOUND_IMAADPCM )
	{
		const TUINT32 uiBlockBytes = BLOCK_BYTES * iChannels;
		const TUINT32 uiNumBlocks  = rInfo.uiCompressed / uiBlockBytes;

		for ( TUINT32 b = 0; b < uiNumBlocks && b * BLOCK_FRAMES < rInfo.uiLength; b++ )
			DecodeImaBlock( rInfo, a_pSample->pData + b * uiBlockBytes, pDecoded + b * BLOCK_FRAMES * iChannels );
	}
	else if ( rInfo.uiMode & FSOUND_8BITS )
	{
		const TBOOL bUnsigned = ( rInfo.uiMode & FSOUND_UNSIGNED ) != 0;

		for ( TUINT32 i = 0; i < rInfo.uiLength * iChannels; i++ )
			pDecoded[ i ] = bUnsigned ? TINT16( ( TINT( a_pSample->pData[ i ] ) - 128 ) << 8 ) : TINT16( TINT8( a_pSample->pData[ i ] ) << 8 );
	}
	else
	{
		TUtil::MemCopy( pDecoded, a_pSample->pData, TMath::Min( rInfo.uiCompressed, rInfo.uiLength * iChannels * 2 ) );
	}

	return pDecoded;
}

//-----------------------------------------------------------------------------
// Mixing
//-----------------------------------------------------------------------------

static TBOOL IsMultichannel( const SampleInfo& a_rInfo )
{
	return ( a_rInfo.uiMode & FSOUND_MULTICHANNEL ) != 0 || a_rInfo.iChannels > 2;
}

#ifdef TOSHI_SKU_SWITCH
//-----------------------------------------------------------------------------
// Barnyard-NX: stream read-ahead. The mixer used to read each block from the card under the audio lock, and a read
// now and then takes 40-60 ms on the console: the game thread waited for the lock that long (2026-12-16). A thread
// of its own reads the blocks ahead of the mixer, in chunks of about 32 KiB, into a few slots per stream; the mixer
// only copies from them. Each slot carries a sequence tag (odd while it is being written) so the mixer never takes a
// half-written block, and a stream is freed by the reader once it has been closed.
//-----------------------------------------------------------------------------
static constexpr TINT     READAHEAD_SLOTS       = 8;
static constexpr TUINT32  READAHEAD_CHUNK_BYTES = 32 * 1024;

struct STREAMREADAHEAD
{
	FSOUND_STREAM*       pStream;
	TFile*               pFile;
	std::atomic<TINT>    iWant;     // the chunk the mixer is in: (sub << 20) | chunk, -1 for none
	std::atomic<TBOOL>   bClosed;   // the game closed the stream: the reader frees it
	std::atomic<TUINT32> auiSeq[ READAHEAD_SLOTS ];
	std::atomic<TINT>    aiTag[ READAHEAD_SLOTS ]; // (sub << 20) | chunk held, -1 for none
	TUINT8*              pData;     // READAHEAD_SLOTS chunks
	std::atomic<TUINT32> uiCopied;  // blocks the mixer took from the slots
	std::atomic<TUINT32> uiStarved; // mixes it had to wait in after its first block (an audible gap)
	TUINT32              uiLogged;
	STREAMREADAHEAD*     pNext;
};

static Mutex            s_oReadAheadMutex; // the list only, never held across a read
static STREAMREADAHEAD* s_pReadAheads;
static Thread           s_oReadAheadThread;
static TBOOL            s_bReadAheadThread;

static TUINT32 StreamBlockBytes( const SampleInfo& a_rInfo )
{
	return ( a_rInfo.uiMode & FSOUND_IMAADPCM ) ? BLOCK_BYTES * a_rInfo.iChannels : BLOCK_FRAMES * a_rInfo.iChannels * sizeof( TINT16 );
}

static TUINT32 StreamChunkBlocks( const SampleInfo& a_rInfo )
{
	return TMath::Max( READAHEAD_CHUNK_BYTES / StreamBlockBytes( a_rInfo ), TUINT32( 1 ) );
}

static TUINT32 StreamChunks( const SampleInfo& a_rInfo )
{
	const TUINT32 uiBlocks = ( a_rInfo.uiLength + BLOCK_FRAMES - 1 ) / BLOCK_FRAMES;
	return TMath::Max( ( uiBlocks + StreamChunkBlocks( a_rInfo ) - 1 ) / StreamChunkBlocks( a_rInfo ), TUINT32( 1 ) );
}

static void FreeReadAhead( STREAMREADAHEAD* a_pAhead )
{
	FSOUND_STREAM* pStream = a_pAhead->pStream;
	if ( a_pAhead->pFile ) a_pAhead->pFile->Destroy();
	TFree( a_pAhead->pData );
	TFree( pStream->pSubs );
	delete a_pAhead;
	delete pStream;
}

// Reads one chunk the stream will need soon into a slot it doesn't need; TFALSE when it has all it needs
static TBOOL ReadAheadOnce( STREAMREADAHEAD* a_pAhead )
{
	const TINT iWant = a_pAhead->iWant.load( std::memory_order_acquire );
	if ( iWant < 0 ) return TFALSE;

	FSOUND_STREAM*    pStream = a_pAhead->pStream;
	const TINT        iSub    = iWant >> 20;
	if ( iSub >= pStream->iNumSubs ) return TFALSE;
	const SampleInfo& rInfo   = pStream->pSubs[ iSub ];
	const TINT        iChunks = TINT( StreamChunks( rInfo ) );
	TINT              iAhead  = TMath::Min( READAHEAD_SLOTS - 2, iChunks );

	// The chunks wanted: the one before the mixer's (at a chunk's end the mixer reads both, the next frame is
	// interpolated), its own and the ones after it (wrapping: streams loop), and the one its loop starts in
	TINT aiWanted[ READAHEAD_SLOTS ];
	for ( TINT i = 0; i < iAhead; i++ )
		aiWanted[ i ] = ( iSub << 20 ) | ( ( ( iWant & 0xFFFFF ) + iChunks - 1 + i ) % iChunks );

	const TINT iLoopChunk = ( iSub << 20 ) | TINT( ( rInfo.uiLoopStart / BLOCK_FRAMES ) / StreamChunkBlocks( rInfo ) % TUINT32( iChunks ) );
	TBOOL      bLoopIn    = TFALSE;
	for ( TINT i = 0; i < iAhead; i++ )
		bLoopIn |= aiWanted[ i ] == iLoopChunk;
	if ( !bLoopIn ) aiWanted[ iAhead++ ] = iLoopChunk;

	auto IsWanted = [ & ]( TINT a_iTag ) {
		for ( TINT i = 0; i < iAhead; i++ )
			if ( aiWanted[ i ] == a_iTag ) return TTRUE;
		return TFALSE;
	};

	for ( TINT i = 0; i < iAhead; i++ )
	{
		TBOOL bHeld = TFALSE;
		for ( TINT k = 0; k < READAHEAD_SLOTS && !bHeld; k++ )
			bHeld = a_pAhead->aiTag[ k ].load( std::memory_order_relaxed ) == aiWanted[ i ];
		if ( bHeld ) continue;

		TINT iSlot = -1;
		for ( TINT k = 0; k < READAHEAD_SLOTS && iSlot < 0; k++ )
			if ( !IsWanted( a_pAhead->aiTag[ k ].load( std::memory_order_relaxed ) ) ) iSlot = k;
		if ( iSlot < 0 ) return TFALSE;

		if ( !a_pAhead->pFile )
		{
			a_pAhead->pFile = TFile::Create( pStream->szPath );
			if ( !a_pAhead->pFile ) return TFALSE;
		}

		const TUINT32 uiChunk  = TUINT32( aiWanted[ i ] & 0xFFFFF );
		const TUINT32 uiBytes  = StreamChunkBlocks( rInfo ) * StreamBlockBytes( rInfo );
		const TUINT32 uiOffset = pStream->uiBase + rInfo.uiOffset + uiChunk * uiBytes;
		TUINT8*       pSlot    = a_pAhead->pData + iSlot * READAHEAD_CHUNK_BYTES;

		a_pAhead->auiSeq[ iSlot ].fetch_add( 1, std::memory_order_acq_rel ); // odd: being written
		a_pAhead->aiTag[ iSlot ].store( aiWanted[ i ], std::memory_order_relaxed );
		AUDIO_TIMED_BEGIN();
		a_pAhead->pFile->Seek( uiOffset, TSEEK_SET );
		const TSIZE uiRead = a_pAhead->pFile->Read( pSlot, uiBytes );
		AUDIO_TIMED_END( "stream read-ahead (no lock)", pStream->szPath );
		if ( uiRead < uiBytes ) TUtil::MemClear( pSlot + uiRead, uiBytes - uiRead );
		a_pAhead->auiSeq[ iSlot ].fetch_add( 1, std::memory_order_release );
		return TTRUE;
	}

	return TFALSE;
}

static void ReadAheadThread( void* )
{
	for ( ;; )
	{
		TBOOL bRead = TFALSE;

		STREAMREADAHEAD* pFree = TNULL;

		mutexLock( &s_oReadAheadMutex );
		STREAMREADAHEAD** ppAhead = &s_pReadAheads;
		while ( STREAMREADAHEAD* pAhead = *ppAhead )
		{
			if ( pAhead->bClosed.load( std::memory_order_acquire ) )
			{
				*ppAhead      = pAhead->pNext;
				pAhead->pNext = pFree;
				pFree         = pAhead;
				continue;
			}
			ppAhead = &pAhead->pNext;
		}
		STREAMREADAHEAD* apAheads[ 32 ];
		TINT             iAheads = 0;
		for ( STREAMREADAHEAD* p = s_pReadAheads; p && iAheads < 32; p = p->pNext )
			apAheads[ iAheads++ ] = p;
		mutexUnlock( &s_oReadAheadMutex );

		while ( pFree )
		{
			STREAMREADAHEAD* pNext = pFree->pNext;
			FreeReadAhead( pFree );
			pFree = pNext;
		}

		// Only this thread frees a stream, so the ones listed stay valid while it reads
		for ( TINT i = 0; i < iAheads; i++ )
		{
			STREAMREADAHEAD* p = apAheads[ i ];
			if ( p->bClosed.load( std::memory_order_acquire ) ) continue;
			bRead |= ReadAheadOnce( p );

			const TUINT32 uiStarved = p->uiStarved.load( std::memory_order_relaxed );
			if ( uiStarved != p->uiLogged )
			{
				char szLine[ 320 ];
				snprintf( szLine, sizeof( szLine ), "[audio] stream starved %u times (%u blocks played): %s\n", uiStarved, p->uiCopied.load(), p->pStream->szPath );
				Switch_Log( szLine );
				p->uiLogged = uiStarved;
			}
		}

		if ( !bRead ) svcSleepThread( 4000000 );
	}
}

static void StartReadAhead( FSOUND_STREAM* a_pStream )
{
	STREAMREADAHEAD* pAhead = new STREAMREADAHEAD;
	pAhead->pStream = a_pStream;
	pAhead->pFile   = TNULL;
	pAhead->iWant.store( -1 );
	pAhead->bClosed.store( TFALSE );
	pAhead->uiCopied.store( 0 );
	pAhead->uiStarved.store( 0 );
	pAhead->uiLogged = 0;
	for ( TINT k = 0; k < READAHEAD_SLOTS; k++ )
	{
		pAhead->auiSeq[ k ].store( 0 );
		pAhead->aiTag[ k ].store( -1 );
	}
	pAhead->pData       = TSTATICCAST( TUINT8, TMalloc( READAHEAD_SLOTS * READAHEAD_CHUNK_BYTES ) );
	a_pStream->pReadAhead = pAhead;

	mutexLock( &s_oReadAheadMutex );
	pAhead->pNext = s_pReadAheads;
	s_pReadAheads = pAhead;
	if ( !s_bReadAheadThread )
	{
		s_bReadAheadThread = TTRUE;
		// Above the game thread's priority (it mostly waits for the card), core 2 with the other helpers
		if ( R_SUCCEEDED( threadCreate( &s_oReadAheadThread, ReadAheadThread, TNULL, TNULL, 0x8000, 0x2A, 2 ) ) )
			threadStart( &s_oReadAheadThread );
	}
	mutexUnlock( &s_oReadAheadMutex );
}

// The mixer's copy of a block from the read-ahead slots; TFALSE when it isn't read yet
static TBOOL ReadAheadBlock( FSOUND_STREAM* a_pStream, const SampleInfo& a_rInfo, TINT a_iBlock, TUINT8* a_pOut, TUINT32 a_uiBytes )
{
	STREAMREADAHEAD* pAhead      = a_pStream->pReadAhead;
	const TINT       iSub        = TINT( &a_rInfo - a_pStream->pSubs );
	const TUINT32    uiPerChunk  = StreamChunkBlocks( a_rInfo );
	const TINT       iTag        = ( iSub << 20 ) | TINT( TUINT32( a_iBlock ) / uiPerChunk );
	pAhead->iWant.store( iTag, std::memory_order_release );

	for ( TINT k = 0; k < READAHEAD_SLOTS; k++ )
	{
		const TUINT32 uiSeq = pAhead->auiSeq[ k ].load( std::memory_order_acquire );
		if ( ( uiSeq & 1 ) || pAhead->aiTag[ k ].load( std::memory_order_relaxed ) != iTag ) continue;

		TUtil::MemCopy( a_pOut, pAhead->pData + k * READAHEAD_CHUNK_BYTES + ( TUINT32( a_iBlock ) % uiPerChunk ) * a_uiBytes, a_uiBytes );
		std::atomic_thread_fence( std::memory_order_acquire );
		if ( pAhead->auiSeq[ k ].load( std::memory_order_relaxed ) == uiSeq )
		{
			pAhead->uiCopied.fetch_add( 1, std::memory_order_relaxed );
			return TTRUE;
		}
	}

	if ( pAhead->uiCopied.load( std::memory_order_relaxed ) ) pAhead->uiStarved.fetch_add( 1, std::memory_order_relaxed );
	return TFALSE;
}
#endif

static const TINT16* GetStreamFrame( FSOUND_STREAM* a_pStream, const SampleInfo& a_rInfo, TINT a_iFrame )
{
	const TINT iChannels = a_rInfo.iChannels;
	const TINT iBlock    = a_iFrame / BLOCK_FRAMES;

	if ( iChannels > MAX_VOICES )
		return TNULL;

	if ( iBlock != a_pStream->iCachedBlock )
	{
		const TBOOL   bCompressed  = ( a_rInfo.uiMode & FSOUND_IMAADPCM ) != 0;
		const TUINT32 uiBlockBytes = bCompressed ? BLOCK_BYTES * iChannels : BLOCK_FRAMES * iChannels * sizeof( TINT16 );
		const TUINT32 uiOffset     = a_pStream->uiBase + a_rInfo.uiOffset + iBlock * uiBlockBytes;

		TUINT8  aCompressed[ BLOCK_BYTES * MAX_VOICES ];
		TUINT8* pBlock = bCompressed ? aCompressed : TREINTERPRETCAST( TUINT8*, a_pStream->aiBlock );

		if ( a_pStream->pMemory )
		{
			TUtil::MemCopy( pBlock, a_pStream->pMemory + uiOffset, uiBlockBytes );
		}
#ifdef TOSHI_SKU_SWITCH
		else if ( a_pStream->pReadAhead )
		{
			a_pStream->bWaiting = !ReadAheadBlock( a_pStream, a_rInfo, iBlock, pBlock, uiBlockBytes );

			if ( a_pStream->bWaiting )
			{
				s_iStreamWaits = s_iStreamWaits + 1;
				return TNULL;
			}
		}
#endif
		else
		{
			if ( !a_pStream->pFile )
				a_pStream->pFile = TFile::Create( a_pStream->szPath );

			if ( !a_pStream->pFile )
				return TNULL;

			// Never a download here: the game thread waits for the audio lock this runs under
			a_pStream->pFile->Seek( uiOffset, TSEEK_SET );
#ifdef __EMSCRIPTEN__
			a_pStream->bWaiting = !TSTATICCAST( TNativeFile, a_pStream->pFile )->ReadIfCached( pBlock, uiBlockBytes );
#else
			// Barnyard-NX: local storage, the read blocks briefly (TODO: read-ahead off the audio lock)
			AUDIO_TIMED_BEGIN();
			a_pStream->bWaiting = a_pStream->pFile->Read( pBlock, uiBlockBytes ) == 0;
			AUDIO_TIMED_END( "stream read (mixer, under the lock)", a_pStream->szPath );
#endif

			if ( a_pStream->bWaiting )
			{
				s_iStreamWaits = s_iStreamWaits + 1;
				return TNULL;
			}
		}

		if ( bCompressed )
			DecodeImaBlock( a_rInfo, aCompressed, a_pStream->aiBlock );

		a_pStream->iCachedBlock = iBlock;
	}

	return a_pStream->aiBlock + ( a_iFrame % BLOCK_FRAMES ) * iChannels;
}

static void MixChannel( Channel& a_rChannel, TFLOAT* a_pOut, TINT a_iFrames )
{
	const SampleInfo& rInfo = *a_rChannel.pInfo;

	if ( a_rChannel.pSample && !a_rChannel.pSample->pDecoded )
		a_rChannel.pSample->pDecoded = DecodeSampleData( a_rChannel.pSample );

	TFLOAT fGain = a_rChannel.aiVolumes[ 0 ] / 255.0f;
	TFLOAT fPan  = a_rChannel.aiPans[ 0 ] < 0 ? 0.5f : a_rChannel.aiPans[ 0 ] / 255.0f;

	if ( a_rChannel.b3D )
	{
		const TFLOAT fX = a_rChannel.afPosition[ 0 ] - s_afListener[ 0 ];
		const TFLOAT fY = a_rChannel.afPosition[ 1 ] - s_afListener[ 1 ];
		const TFLOAT fZ = a_rChannel.afPosition[ 2 ] - s_afListener[ 2 ];

		const TFLOAT fDistance = sqrtf( fX * fX + fY * fY + fZ * fZ );

		if ( fDistance > a_rChannel.fMinDistance )
			fGain *= a_rChannel.fMinDistance / fDistance;

		if ( fDistance > 0.001f )
			fPan = 0.5f + 0.5f * ( fX * s_afRight[ 0 ] + fY * s_afRight[ 1 ] + fZ * s_afRight[ 2 ] ) / fDistance;
	}

	const TFLOAT fLeftGain  = fGain * sqrtf( 1.0f - fPan );
	const TFLOAT fRightGain = fGain * sqrtf( fPan );
	const double dStep      = double( a_rChannel.iFrequency ) / MIX_RATE;
	const TINT   iChannels  = rInfo.iChannels;

	// Multichannel sounds are one mono voice per channel, each with its own volume and pan
	TFLOAT afVoiceLeft[ MAX_VOICES ];
	TFLOAT afVoiceRight[ MAX_VOICES ];

	for ( TINT i = 0; i < a_rChannel.iNumVoices; i++ )
	{
		const TFLOAT fVoiceGain = a_rChannel.aiVolumes[ i ] / 255.0f;
		const TFLOAT fVoicePan  = a_rChannel.aiPans[ i ] < 0 ? 0.5f : a_rChannel.aiPans[ i ] / 255.0f;

		afVoiceLeft[ i ]  = fVoiceGain * sqrtf( 1.0f - fVoicePan );
		afVoiceRight[ i ] = fVoiceGain * sqrtf( fVoicePan );
	}

	double dLoopStart, dLoopEnd;
	GetLoopRange( rInfo, dLoopStart, dLoopEnd );

	const double dLength = rInfo.uiLength;

	for ( TINT i = 0; i < a_iFrames; i++ )
	{
		const TINT iFrame = TINT( a_rChannel.dPosition );

		if ( iFrame >= TINT( dLength ) || iFrame < 0 )
			break;

		const TINT16* pFrame = a_rChannel.pSample ? a_rChannel.pSample->pDecoded + iFrame * iChannels : GetStreamFrame( a_rChannel.pStream, rInfo, iFrame );

		// The stream goes on from here once its data is loaded
		if ( !pFrame && a_rChannel.pStream && a_rChannel.pStream->bWaiting )
			break;

		if ( pFrame )
		{
			TFLOAT afFrame[ MAX_VOICES ];
			const TINT iUsed = TMath::Min( iChannels, MAX_VOICES );

			for ( TINT k = 0; k < iUsed; k++ )
				afFrame[ k ] = pFrame[ k ] / 32768.0f;

			// Most sounds are 11 to 22 kHz, without this they come out harsh. A looping sound continues at its start
			TINT iNext = iFrame + 1;

			if ( a_rChannel.uiLoop && iNext >= TINT( dLoopEnd ) )
				iNext = TINT( dLoopStart );

			if ( iNext < TINT( dLength ) )
			{
				const TINT16* pNext  = a_rChannel.pSample ? a_rChannel.pSample->pDecoded + iNext * iChannels : GetStreamFrame( a_rChannel.pStream, rInfo, iNext );
				const TFLOAT  fBlend = TFLOAT( a_rChannel.dPosition - iFrame );

				if ( pNext )
				{
					for ( TINT k = 0; k < iUsed; k++ )
						afFrame[ k ] += ( pNext[ k ] / 32768.0f - afFrame[ k ] ) * fBlend;
				}
			}

			if ( a_rChannel.iNumVoices > 1 )
			{
				for ( TINT k = 0; k < a_rChannel.iNumVoices; k++ )
				{
					a_pOut[ i * 2 + 0 ] += afFrame[ k ] * afVoiceLeft[ k ];
					a_pOut[ i * 2 + 1 ] += afFrame[ k ] * afVoiceRight[ k ];
				}
			}
			else
			{
				a_pOut[ i * 2 + 0 ] += afFrame[ 0 ] * fLeftGain;
				a_pOut[ i * 2 + 1 ] += afFrame[ iChannels > 1 ? 1 : 0 ] * fRightGain;
			}
		}

		if ( a_rChannel.bBackwards )
		{
			a_rChannel.dPosition -= dStep;

			if ( a_rChannel.dPosition < dLoopStart )
			{
				a_rChannel.dPosition  = dLoopStart;
				a_rChannel.bBackwards = TFALSE;
			}
		}
		else
		{
			a_rChannel.dPosition += dStep;

			if ( a_rChannel.uiLoop && a_rChannel.dPosition >= dLoopEnd && dLoopEnd > dLoopStart )
			{
				if ( a_rChannel.uiLoop & FSOUND_LOOP_BIDI )
				{
					a_rChannel.dPosition  = dLoopEnd - 1.0;
					a_rChannel.bBackwards = TTRUE;
				}
				else
				{
					a_rChannel.dPosition = dLoopStart + fmod( a_rChannel.dPosition - dLoopStart, dLoopEnd - dLoopStart );
				}
			}
		}
	}
}

static TBOOL IsChannelPlaying( const Channel& a_rChannel )
{
	if ( !a_rChannel.pSample && !a_rChannel.pStream )
		return TFALSE;

	return a_rChannel.uiLoop != 0 || a_rChannel.dPosition < a_rChannel.pInfo->uiLength;
}

//-----------------------------------------------------------------------------
// Movie sound
//-----------------------------------------------------------------------------

// Holds the sound the movies have ahead of their picture (at most 0.8 s in the game's files) with room to spare
static constexpr TUINT32 MOVIE_RING_FRAMES = 1 << 16;

static TINT16 s_aiMovieRing[ MOVIE_RING_FRAMES * 2 ];

struct MovieVoice
{
	TBOOL   bActive;
	TBOOL   bDraining;
	double  dPosition;
	double  dStep;
	TUINT32 uiWritten;
	TUINT32 uiPosition;
	TINT    iVolume;
	TINT    iSoundOn;
	TINT    iPaused;
};

static MovieVoice s_oMovieVoice = { TFALSE, TFALSE, 0.0, 1.0, 0, 0, 32768, 1, 1 };

TBOOL AMovieVoice_IsMixerRunning()
{
	return s_bMixing;
}

void AMovieVoice_Start( TINT a_iSampleRate )
{
	ScopedAudioLock oLock;

	s_oMovieVoice.bActive   = TTRUE;
	s_oMovieVoice.bDraining = TFALSE;
	s_oMovieVoice.dPosition = 0.0;
	s_oMovieVoice.dStep     = double( a_iSampleRate ) / MIX_RATE;
	s_oMovieVoice.iPaused   = 1;
	s_oMovieVoice.iSoundOn  = 1;
	s_oMovieVoice.iVolume   = 32768;

	__atomic_store_n( &s_oMovieVoice.uiWritten, 0, __ATOMIC_RELEASE );
	__atomic_store_n( &s_oMovieVoice.uiPosition, 0, __ATOMIC_RELEASE );
}

void AMovieVoice_Stop( TBOOL a_bPlayRemaining )
{
	ScopedAudioLock oLock;

	s_oMovieVoice.bDraining = a_bPlayRemaining;

	if ( a_bPlayRemaining )
		s_oMovieVoice.iPaused = 0;
	else
		s_oMovieVoice.bActive = TFALSE;
}

void AMovieVoice_Write( const TFLOAT* a_pSamples, TINT a_iChannels, TINT a_iFrames )
{
	const TUINT32 uiWritten = s_oMovieVoice.uiWritten;
	const TINT    iRight    = a_iChannels > 1 ? 1 : 0;

	for ( TINT i = 0; i < a_iFrames; i++ )
	{
		const TUINT32 uiAt = ( uiWritten + i ) & ( MOVIE_RING_FRAMES - 1 );

		const TFLOAT fLeft  = a_pSamples[ i * a_iChannels ] * 32767.0f;
		const TFLOAT fRight = a_pSamples[ i * a_iChannels + iRight ] * 32767.0f;

		s_aiMovieRing[ uiAt * 2 + 0 ] = TINT16( fLeft > 32767.0f ? 32767 : ( fLeft < -32768.0f ? -32768 : TINT( fLeft ) ) );
		s_aiMovieRing[ uiAt * 2 + 1 ] = TINT16( fRight > 32767.0f ? 32767 : ( fRight < -32768.0f ? -32768 : TINT( fRight ) ) );
	}

	__atomic_store_n( &s_oMovieVoice.uiWritten, uiWritten + a_iFrames, __ATOMIC_RELEASE );
}

void AMovieVoice_SetPaused( TBOOL a_bPaused )
{
	__atomic_store_n( &s_oMovieVoice.iPaused, a_bPaused ? 1 : 0, __ATOMIC_RELAXED );
}

void AMovieVoice_SetVolume( TINT a_iVolume )
{
	__atomic_store_n( &s_oMovieVoice.iVolume, a_iVolume, __ATOMIC_RELAXED );
}

void AMovieVoice_SetSoundOn( TBOOL a_bOn )
{
	__atomic_store_n( &s_oMovieVoice.iSoundOn, a_bOn ? 1 : 0, __ATOMIC_RELAXED );
}

TUINT32 AMovieVoice_GetPosition()
{
	return __atomic_load_n( &s_oMovieVoice.uiPosition, __ATOMIC_ACQUIRE );
}

// Called with the audio lock held
static void MixMovieVoice( TFLOAT* a_pOut, TINT a_iFrames )
{
	if ( !s_oMovieVoice.bActive || __atomic_load_n( &s_oMovieVoice.iPaused, __ATOMIC_RELAXED ) )
		return;

	const TUINT32 uiWritten = __atomic_load_n( &s_oMovieVoice.uiWritten, __ATOMIC_ACQUIRE );
	const TBOOL   bSoundOn  = __atomic_load_n( &s_oMovieVoice.iSoundOn, __ATOMIC_RELAXED ) != 0;
	const TFLOAT  fGain     = bSoundOn ? __atomic_load_n( &s_oMovieVoice.iVolume, __ATOMIC_RELAXED ) / ( 32768.0f * 32768.0f ) : 0.0f;
	const double  dStep     = s_oMovieVoice.dStep;
	double        dPosition = s_oMovieVoice.dPosition;

	for ( TINT i = 0; i < a_iFrames; i++ )
	{
		const TUINT32 uiFrame = TUINT32( dPosition );

		if ( uiFrame < uiWritten )
		{
			const TUINT32 uiNext = uiFrame + 1 < uiWritten ? uiFrame + 1 : uiFrame;
			const TINT16* pA     = s_aiMovieRing + ( uiFrame & ( MOVIE_RING_FRAMES - 1 ) ) * 2;
			const TINT16* pB     = s_aiMovieRing + ( uiNext & ( MOVIE_RING_FRAMES - 1 ) ) * 2;
			const TFLOAT  fT     = TFLOAT( dPosition - uiFrame );

			a_pOut[ i * 2 + 0 ] += ( pA[ 0 ] + ( pB[ 0 ] - pA[ 0 ] ) * fT ) * fGain;
			a_pOut[ i * 2 + 1 ] += ( pA[ 1 ] + ( pB[ 1 ] - pA[ 1 ] ) * fT ) * fGain;
		}

		dPosition += dStep;
	}

	s_oMovieVoice.dPosition = dPosition;
	__atomic_store_n( &s_oMovieVoice.uiPosition, TUINT32( dPosition ), __ATOMIC_RELEASE );

	if ( s_oMovieVoice.bDraining && TUINT32( dPosition ) >= uiWritten )
		s_oMovieVoice.bActive = TFALSE;
}

static void* MixThread( void* )
{
	double dLast         = emscripten_get_now();
	double dDebt         = 0.0;
	TINT   iLastRead     = -1;
	double dLastReadTime = 0.0;
	double dFollowStart  = 0.0;
	double dLastGrowth   = 0.0;

	for ( ;; )
	{
		const double dNow = emscripten_get_now();
		dDebt += ( dNow - dLast ) * MIX_RATE / 1000.0;
		dLast = dNow;

		const TINT iRead = __atomic_load_n( &s_iRingRead, __ATOMIC_ACQUIRE );

		if ( iRead != iLastRead )
		{
			iLastRead     = iRead;
			dLastReadTime = dNow;
		}

		if ( iRead >= 0 && dNow - dLastReadTime < 200.0 )
		{
			TINT iAhead = ( __atomic_load_n( &s_iRingWrite, __ATOMIC_RELAXED ) - iRead ) & 0x7FFFFFFF;

			if ( iAhead > RING_FRAMES )
				iAhead = 0;

			if ( dFollowStart == 0.0 )
				dFollowStart = dNow;

			// The speaker caught up: stay further ahead from now on
			if ( iAhead < 128 && dNow - dFollowStart > 2000.0 && dNow - dLastGrowth > 1000.0 && s_iAheadFrames < MAX_AHEAD_FRAMES )
			{
				WASM_SetAudioLead( s_iAheadFrames + 1024 );
				dLastGrowth    = dNow;
			}

			const TINT iTarget = s_iAheadFrames;
			dDebt              = iAhead < iTarget ? double( ( iTarget - iAhead + MIX_CHUNK - 1 ) / MIX_CHUNK * MIX_CHUNK ) : 0.0;
		}
		else
		{
			dFollowStart = 0.0;
		}

		while ( dDebt >= MIX_CHUNK )
		{
			dDebt -= MIX_CHUNK;

			TFLOAT afMix[ MIX_CHUNK * 2 ];
			TUtil::MemClear( afMix, sizeof( afMix ) );

			pthread_mutex_lock( &s_oMutex );

			for ( Channel& rChannel : s_aChannels )
			{
				if ( !rChannel.bPaused && IsChannelPlaying( rChannel ) )
				{
					if ( rChannel.dRequested > 0.0 )
					{
						const TFLOAT fWaitMs = TFLOAT( dNow - rChannel.dRequested );

						if ( fWaitMs > s_fWorstStartMs )
							s_fWorstStartMs = fWaitMs;

						rChannel.dRequested = 0.0;
					}

					MixChannel( rChannel, afMix, MIX_CHUNK );
				}
			}

			MixMovieVoice( afMix, MIX_CHUNK );

			pthread_mutex_unlock( &s_oMutex );

			TINT iWrite = __atomic_load_n( &s_iRingWrite, __ATOMIC_RELAXED );

			for ( TINT i = 0; i < MIX_CHUNK; i++ )
			{
				const TINT iAt = ( iWrite + i ) & ( RING_FRAMES - 1 );

				s_afRing[ iAt * 2 + 0 ] = TMath::Max( TMath::Min( afMix[ i * 2 + 0 ], 1.0f ), -1.0f );
				s_afRing[ iAt * 2 + 1 ] = TMath::Max( TMath::Min( afMix[ i * 2 + 1 ], 1.0f ), -1.0f );
			}

			__atomic_store_n( &s_iRingWrite, ( iWrite + MIX_CHUNK ) & 0x7FFFFFFF, __ATOMIC_RELEASE );

			// Too much catching up means the page was away
			if ( dDebt > RING_FRAMES )
				dDebt = 0.0;
		}

		usleep( 3000 );
	}

	return TNULL;
}

//-----------------------------------------------------------------------------
// Channels
//-----------------------------------------------------------------------------

static TINT MakeHandle( const Channel& a_rChannel )
{
	return TINT( &a_rChannel - s_aChannels ) | ( a_rChannel.iGeneration << 12 );
}

// Same as FMOD: a handle is the whole channel, a plain number from FSOUND_GetSubChannel is one voice of it
static Channel* GetChannel( TINT a_iHandle, TINT* a_piOutVoice = TNULL )
{
	if ( a_piOutVoice )
		*a_piOutVoice = -1;

	if ( a_iHandle < 0 )
		return TNULL;

	TINT       iSlot       = a_iHandle & 0xFFF;
	const TINT iGeneration = a_iHandle >> 12;

	if ( iGeneration == 0 )
	{
		TINT iVoice = 0;

		if ( iSlot >= MAX_CHANNELS )
		{
			iVoice = ( iSlot - MAX_CHANNELS ) % MAX_VOICES;
			iSlot  = ( iSlot - MAX_CHANNELS ) / MAX_VOICES;
		}

		if ( iSlot >= MAX_CHANNELS )
			return TNULL;

		if ( a_piOutVoice )
			*a_piOutVoice = iVoice;

		return &s_aChannels[ iSlot ];
	}

	if ( iSlot >= MAX_CHANNELS || s_aChannels[ iSlot ].iGeneration != iGeneration )
		return TNULL;

	return &s_aChannels[ iSlot ];
}

template <class Func>
static signed char ForChannels( TINT a_iHandle, Func a_fnFunc )
{
	ScopedAudioLock oLock;

	if ( a_iHandle == FSOUND_ALL )
	{
		for ( Channel& rChannel : s_aChannels )
		{
			if ( rChannel.pSample || rChannel.pStream )
				a_fnFunc( rChannel );
		}

		return 1;
	}

	Channel* pChannel = GetChannel( a_iHandle );

	if ( !pChannel )
		return 0;

	a_fnFunc( *pChannel );
	return 1;
}

static void SetVoiceValue( Channel& a_rChannel, TINT a_iVoice, TINT a_iValue, TINT( Channel::*a_pValues )[ MAX_VOICES ] )
{
	if ( a_iVoice >= 0 )
	{
		if ( a_iVoice < a_rChannel.iNumVoices )
			( a_rChannel.*a_pValues )[ a_iVoice ] = a_iValue;

		return;
	}

	for ( TINT i = 0; i < a_rChannel.iNumVoices; i++ )
		( a_rChannel.*a_pValues )[ i ] = a_iValue;
}

static signed char SetVoiceValues( TINT a_iHandle, TINT a_iValue, TINT( Channel::*a_pValues )[ MAX_VOICES ] )
{
	ScopedAudioLock oLock;

	if ( a_iHandle == FSOUND_ALL )
	{
		for ( Channel& rChannel : s_aChannels )
			SetVoiceValue( rChannel, -1, a_iValue, a_pValues );

		return 1;
	}

	TINT     iVoice;
	Channel* pChannel = GetChannel( a_iHandle, &iVoice );

	if ( !pChannel )
		return 0;

	SetVoiceValue( *pChannel, iVoice, a_iValue, a_pValues );
	return 1;
}

static void SetupVoices( Channel& a_rChannel, const SampleInfo& a_rInfo, TINT a_iVolume )
{
	a_rChannel.iNumVoices = IsMultichannel( a_rInfo ) ? TMath::Min( a_rInfo.iChannels, MAX_VOICES ) : 1;

	for ( TINT i = 0; i < a_rChannel.iNumVoices; i++ )
	{
		a_rChannel.aiVolumes[ i ] = a_iVolume;
		a_rChannel.aiPans[ i ]    = a_rChannel.iNumVoices > 1 ? ( ( i & 1 ) ? 255 : 0 ) : a_rInfo.iPan;
	}
}

static Channel* StartChannel( TINT a_iWanted )
{
	Channel* pChannel = TNULL;

	if ( a_iWanted < 0 )
	{
		for ( Channel& rChannel : s_aChannels )
		{
			if ( !rChannel.bReserved && !IsChannelPlaying( rChannel ) )
			{
				pChannel = &rChannel;
				break;
			}
		}
	}
	else
	{
		pChannel = &s_aChannels[ a_iWanted & 0xFFF ];
	}

	if ( !pChannel )
		return TNULL;

	const TBOOL bReserved = pChannel->bReserved;
	TUtil::MemClear( pChannel, sizeof( Channel ) );

	pChannel->bReserved    = bReserved;
	pChannel->iGeneration  = ( s_iNextGeneration++ & 0x7FFFF ) | 1;
	pChannel->fMinDistance = 1.0f;
	pChannel->fMaxDistance = 1000000000.0f;
	pChannel->dRequested   = emscripten_get_now();

	return pChannel;
}

//-----------------------------------------------------------------------------
// FSOUND
//-----------------------------------------------------------------------------

extern "C"
{
	signed char F_API FSOUND_Init( int mixrate, int maxsoftwarechannels, unsigned int flags )
	{
		if ( !s_bMixing )
		{
			s_bMixing = TTRUE;
			pthread_create( &s_oMixThread, TNULL, MixThread, TNULL );
#ifndef __EMSCRIPTEN__
			Posix_AudioOutputStart();
#endif
		}

		return 1;
	}

	void F_API FSOUND_Close()
	{
		ScopedAudioLock oLock;

		for ( Channel& rChannel : s_aChannels )
		{
			rChannel.pSample = TNULL;
			rChannel.pStream = TNULL;
		}
	}

	void F_API FSOUND_Update() {}
	signed char F_API FSOUND_SetOutput( int outputtype ) { return 1; }
	signed char F_API FSOUND_SetBufferSize( int len_ms ) { return 1; }
	signed char F_API FSOUND_SetMinHardwareChannels( int min ) { return 1; }
	int F_API FSOUND_GetMaxChannels() { return MAX_CHANNELS; }
	int F_API FSOUND_GetOutput() { return FSOUND_OUTPUT_DSOUND; }
	void* F_API FSOUND_GetOutputHandle() { return s_aOutputHandle; }

	int F_API FSOUND_GetNumSubChannels( int channel )
	{
		ScopedAudioLock oLock;

		Channel* pChannel = GetChannel( channel );
		return pChannel ? pChannel->iNumVoices : 0;
	}

	int F_API FSOUND_GetSubChannel( int channel, int subchannel )
	{
		ScopedAudioLock oLock;

		Channel* pChannel = GetChannel( channel );

		if ( !pChannel || subchannel < 0 || subchannel >= pChannel->iNumVoices )
			return -1;

		const TINT iSlot = TINT( pChannel - s_aChannels );
		return subchannel == 0 ? iSlot : MAX_CHANNELS + iSlot * MAX_VOICES + subchannel;
	}

	signed char F_API FSOUND_GetNumHWChannels( int* num2d, int* num3d, int* total )
	{
		if ( num2d ) *num2d = 0;
		if ( num3d ) *num3d = 0;
		if ( total ) *total = 0;
		return 1;
	}

	void F_API FSOUND_GetMemoryStats( unsigned int* currentalloced, unsigned int* maxalloced )
	{
		if ( currentalloced ) *currentalloced = 1 << 20;
		if ( maxalloced ) *maxalloced = 1 << 20;
	}

	void F_API FSOUND_3D_SetDistanceFactor( float scale ) {}
	void F_API FSOUND_3D_SetDopplerFactor( float scale ) {}
	void F_API FSOUND_3D_SetRolloffFactor( float scale ) {}

	void F_API FSOUND_3D_Listener_SetAttributes( const float* pos, const float* vel, float fx, float fy, float fz, float tx, float ty, float tz )
	{
		ScopedAudioLock oLock;

		if ( pos )
			TUtil::MemCopy( s_afListener, pos, sizeof( s_afListener ) );

		// Up x forward, FMOD's space is left handed by default
		s_afRight[ 0 ] = ty * fz - tz * fy;
		s_afRight[ 1 ] = tz * fx - tx * fz;
		s_afRight[ 2 ] = tx * fy - ty * fx;
	}

	signed char F_API FSOUND_3D_SetAttributes( int channel, const float* pos, const float* vel )
	{
		return ForChannels( channel, [ & ]( Channel& a_rChannel ) {
			if ( pos ) TUtil::MemCopy( a_rChannel.afPosition, pos, sizeof( a_rChannel.afPosition ) );
		} );
	}

	signed char F_API FSOUND_3D_SetMinMaxDistance( int channel, float min, float max )
	{
		return ForChannels( channel, [ & ]( Channel& a_rChannel ) {
			a_rChannel.fMinDistance = min;
			a_rChannel.fMaxDistance = max;
		} );
	}

	int F_API FSOUND_PlaySoundEx( int channel, FSOUND_SAMPLE* sptr, FSOUND_DSPUNIT* dsp, signed char startpaused )
	{
		if ( !sptr )
			return -1;

		if ( !sptr->pDecoded )
		{
			TINT16* pDecoded = DecodeSampleData( sptr );

			ScopedAudioLock oLock;

			if ( sptr->pDecoded )
				TFree( pDecoded );
			else
				sptr->pDecoded = pDecoded;
		}

		ScopedAudioLock oLock;

		Channel* pChannel = StartChannel( channel );

		if ( !pChannel )
			return -1;

		const SampleInfo& rInfo = sptr->oInfo;

		pChannel->pSample      = sptr;
		pChannel->pInfo        = &rInfo;
		pChannel->uiLoop       = sptr->uiMode & ( FSOUND_LOOP_NORMAL | FSOUND_LOOP_BIDI );
		pChannel->iFrequency   = rInfo.iFrequency;
		pChannel->iPriority    = rInfo.iPriority;
		pChannel->b3D          = ( sptr->uiMode & FSOUND_HW3D ) != 0;
		pChannel->fMinDistance = rInfo.fMinDistance;
		pChannel->fMaxDistance = rInfo.fMaxDistance;
		pChannel->bPaused      = startpaused != 0;

		SetupVoices( *pChannel, rInfo, rInfo.iVolume );

		// The world starts many copies of an ambient loop at once. Sound cards start them a little apart, here they
		// would add up in phase and sound far too loud
		if ( pChannel->uiLoop && rInfo.uiLength > 0 )
		{
			const TUINT32 uiSeed = TUINT32( pChannel->iGeneration ) * 2654435761u;
			pChannel->dPosition  = ( uiSeed >> 8 ) % rInfo.uiLength;
		}

		return MakeHandle( *pChannel );
	}

	signed char F_API FSOUND_StopSound( int channel )
	{
		return ForChannels( channel, []( Channel& a_rChannel ) {
			a_rChannel.pSample = TNULL;
			a_rChannel.pStream = TNULL;
		} );
	}

	signed char F_API FSOUND_SetPaused( int channel, signed char paused )
	{
		return ForChannels( channel, [ & ]( Channel& a_rChannel ) {
			// The game starts sounds paused and sets them up first, the wait counts from here
			if ( a_rChannel.bPaused && !paused && a_rChannel.dRequested > 0.0 )
				a_rChannel.dRequested = emscripten_get_now();

			a_rChannel.bPaused = paused != 0;
		} );
	}

	signed char F_API FSOUND_SetVolume( int channel, int vol )
	{
		return SetVoiceValues( channel, TMath::Max( TMath::Min( vol, 255 ), 0 ), &Channel::aiVolumes );
	}

	signed char F_API FSOUND_SetPan( int channel, int pan )
	{
		return SetVoiceValues( channel, pan == -1 ? -1 : TMath::Max( TMath::Min( pan, 255 ), 0 ), &Channel::aiPans );
	}

	signed char F_API FSOUND_SetFrequency( int channel, int freq )
	{
		return ForChannels( channel, [ & ]( Channel& a_rChannel ) { a_rChannel.iFrequency = freq; } );
	}

	signed char F_API FSOUND_SetPriority( int channel, int priority )
	{
		return ForChannels( channel, [ & ]( Channel& a_rChannel ) { a_rChannel.iPriority = priority; } );
	}

	signed char F_API FSOUND_SetReserved( int channel, signed char reserved )
	{
		ScopedAudioLock oLock;

		TINT     iVoice;
		Channel* pChannel = GetChannel( channel, &iVoice );

		if ( !pChannel )
			return 0;

		// The other voices don't take a channel of their own here
		if ( iVoice <= 0 )
			pChannel->bReserved = reserved != 0;

		return 1;
	}

	signed char F_API FSOUND_GetReserved( int channel )
	{
		ScopedAudioLock oLock;

		Channel* pChannel = GetChannel( channel );
		return pChannel && pChannel->bReserved ? 1 : 0;
	}

	signed char F_API FSOUND_IsPlaying( int channel )
	{
		ScopedAudioLock oLock;

		Channel* pChannel = GetChannel( channel );
		return pChannel && IsChannelPlaying( *pChannel ) ? 1 : 0;
	}

	FSOUND_SAMPLE* F_API FSOUND_GetCurrentSample( int channel )
	{
		ScopedAudioLock oLock;

		Channel* pChannel = GetChannel( channel );

		if ( !pChannel )
			return TNULL;

		if ( pChannel->pStream )
		{
			FSOUND_SAMPLE& rSample = pChannel->pStream->oCurrentSample;

			rSample.oInfo  = *pChannel->pInfo;
			rSample.uiMode = pChannel->pInfo->uiMode;

			return &rSample;
		}

		return pChannel->pSample;
	}

	signed char F_API FSOUND_Sample_SetMode( FSOUND_SAMPLE* sptr, unsigned int mode )
	{
		if ( !sptr )
			return 0;

		sptr->uiMode = ( sptr->uiMode & ~7u ) | ( mode & 7u );
		return 1;
	}

	unsigned int F_API FSOUND_Sample_GetMode( FSOUND_SAMPLE* sptr )
	{
		return sptr ? sptr->uiMode : 0;
	}

	const char* F_API FSOUND_Sample_GetName( FSOUND_SAMPLE* sptr )
	{
		return sptr ? sptr->oInfo.szName : TNULL;
	}

	signed char F_API FSOUND_Sample_GetDefaults( FSOUND_SAMPLE* sptr, int* deffreq, int* defvol, int* defpan, int* defpri )
	{
		if ( !sptr )
			return 0;

		if ( deffreq ) *deffreq = sptr->oInfo.iFrequency;
		if ( defvol ) *defvol = sptr->oInfo.iVolume;
		if ( defpan ) *defpan = sptr->oInfo.iPan;
		if ( defpri ) *defpri = sptr->oInfo.iPriority;
		return 1;
	}

	FMUSIC_MODULE* F_API FMUSIC_LoadSongEx( const char* name_or_data, int offset, int length, unsigned int mode, const int* samplelist, int samplelistnum )
	{
		TUINT8* pBytes = TNULL;
		TUINT32 uiSize = 0;

		if ( mode & FSOUND_LOADMEMORY )
		{
			uiSize = length;
			pBytes = TSTATICCAST( TUINT8, TMalloc( uiSize ) );
			TUtil::MemCopy( pBytes, name_or_data, uiSize );
		}
		else
		{
			TFile* pFile = TFile::Create( name_or_data );

			if ( !pFile )
				return TNULL;

			uiSize = length ? length : pFile->GetSize() - offset;
			pBytes = TSTATICCAST( TUINT8, TMalloc( uiSize ) );

			AUDIO_TIMED_BEGIN();
			pFile->Seek( offset, TSEEK_SET );
			pFile->Read( pBytes, uiSize );
			pFile->Destroy();
			AUDIO_TIMED_END( "song load", name_or_data );
		}

		SampleInfo* pInfos  = TNULL;
		const TINT  iNumber = ParseFSB( pBytes, uiSize, &pInfos );

		if ( iNumber == 0 )
		{
			TFree( pBytes );
			return TNULL;
		}

		FMUSIC_MODULE* pSong = new FMUSIC_MODULE;
		pSong->pBytes        = pBytes;
		pSong->iNumSamples   = iNumber;
		pSong->pSamples      = new FSOUND_SAMPLE[ iNumber ];

		for ( TINT i = 0; i < iNumber; i++ )
		{
			FSOUND_SAMPLE& rSample = pSong->pSamples[ i ];

			rSample.oInfo    = pInfos[ i ];
			rSample.uiMode   = pInfos[ i ].uiMode;
			rSample.pOwner   = pSong;
			rSample.pData    = pBytes + pInfos[ i ].uiOffset;
			rSample.pDecoded = TNULL;
		}

		TFree( pInfos );
		return pSong;
	}

	signed char F_API FMUSIC_FreeSong( FMUSIC_MODULE* mod )
	{
		if ( !mod )
			return 0;

		ScopedAudioLock oLock;

		for ( Channel& rChannel : s_aChannels )
		{
			if ( rChannel.pSample && rChannel.pSample->pOwner == mod )
				rChannel.pSample = TNULL;
		}

		for ( TINT i = 0; i < mod->iNumSamples; i++ )
		{
			if ( mod->pSamples[ i ].pDecoded )
				TFree( mod->pSamples[ i ].pDecoded );
		}

		delete[] mod->pSamples;
		TFree( mod->pBytes );
		delete mod;

		return 1;
	}

	int F_API FMUSIC_GetOpenState( FMUSIC_MODULE* mod ) { return mod ? 0 : -1; }
	int F_API FMUSIC_GetNumSamples( FMUSIC_MODULE* mod ) { return mod ? mod->iNumSamples : 0; }

	FSOUND_SAMPLE* F_API FMUSIC_GetSample( FMUSIC_MODULE* mod, int sampno )
	{
		return mod && sampno >= 0 && sampno < mod->iNumSamples ? &mod->pSamples[ sampno ] : TNULL;
	}

	FSOUND_STREAM* F_API FSOUND_Stream_Open( const char* name_or_data, unsigned int mode, int offset, int length )
	{
		FSOUND_STREAM* pStream = new FSOUND_STREAM;
		TUtil::MemClear( pStream, sizeof( FSOUND_STREAM ) );

		pStream->uiMode       = mode;
		pStream->uiBase       = offset;
		pStream->iCachedBlock = -1;
		pStream->iChannel     = -1;

		TUINT8* pHeader = TNULL;
		TUINT32 uiSize  = 0;

		if ( mode & FSOUND_LOADMEMORY )
		{
			uiSize           = length;
			pStream->pMemory = TSTATICCAST( TUINT8, TMalloc( uiSize ) );
			TUtil::MemCopy( pStream->pMemory, name_or_data, uiSize );
			pHeader = pStream->pMemory;
		}
		else
		{
			T2String8::Copy( pStream->szPath, name_or_data, sizeof( pStream->szPath ) - 1 );

			TFile* pFile = TFile::Create( name_or_data );

			if ( !pFile )
			{
				delete pStream;
				return TNULL;
			}

			uiSize = TMath::Min( TUINT32( length ? length : pFile->GetSize() - offset ), TUINT32( 1024 * 1024 ) );

			// Barnyard-NX: only the FSB's headers are read here (24 bytes, then the sample headers they give the size
			// of), not the first MiB of the file: this runs on the game thread when a stream starts (14 ms for 1 MiB)
			AUDIO_TIMED_BEGIN();
			TUINT8 aFirst[ 24 ];
			pFile->Seek( offset, TSEEK_SET );
			TSIZE uiRead = uiSize >= sizeof( aFirst ) ? pFile->Read( aFirst, sizeof( aFirst ) ) : 0;

			if ( uiRead == sizeof( aFirst ) && memcmp( aFirst, "FSB3", 4 ) == 0 )
				uiSize = TMath::Min( uiSize, TUINT32( sizeof( aFirst ) ) + Read32( aFirst + 8 ) );

			pHeader = TSTATICCAST( TUINT8, TMalloc( TMath::Max( uiSize, TUINT32( sizeof( aFirst ) ) ) ) );
			TUtil::MemCopy( pHeader, aFirst, TMath::Min( TUINT32( uiRead ), uiSize ) );

			if ( uiRead == sizeof( aFirst ) && uiSize > sizeof( aFirst ) )
				uiRead += pFile->Read( pHeader + sizeof( aFirst ), uiSize - sizeof( aFirst ) );
			pFile->Destroy();
			AUDIO_TIMED_END( "stream open header read", name_or_data );

			if ( uiRead != uiSize )
				TERROR( "FSOUND_Stream_Open: '%s' read %u of %u header bytes at %u\n", name_or_data, TUINT32( uiRead ), uiSize, TUINT32( offset ) );
		}

		pStream->iNumSubs = ParseFSB( pHeader, uiSize, &pStream->pSubs );

		if ( pStream->iNumSubs == 0 )
			TERROR( "FSOUND_Stream_Open: '%s' has no FSB samples (offset %u, %u bytes)\n", pStream->pMemory ? "<memory>" : name_or_data, TUINT32( offset ), uiSize );

		if ( !pStream->pMemory )
			TFree( pHeader );

		if ( pStream->iNumSubs == 0 )
		{
			delete pStream;
			return TNULL;
		}

#ifdef TOSHI_SKU_SWITCH
		if ( !pStream->pMemory )
			StartReadAhead( pStream );
#endif

		return pStream;
	}

	static void StopStreamChannel( FSOUND_STREAM* a_pStream )
	{
		if ( a_pStream->iChannel >= 0 )
		{
			Channel& rChannel = s_aChannels[ a_pStream->iChannel ];

			if ( rChannel.pStream == a_pStream )
				rChannel.pStream = TNULL;

			a_pStream->iChannel = -1;
		}
	}

	static Channel* GetStreamChannel( FSOUND_STREAM* a_pStream )
	{
		if ( a_pStream->iChannel >= 0 && s_aChannels[ a_pStream->iChannel ].pStream == a_pStream )
			return &s_aChannels[ a_pStream->iChannel ];

		return TNULL;
	}

	int F_API FSOUND_Stream_PlayEx( int channel, FSOUND_STREAM* stream, FSOUND_DSPUNIT* dsp, signed char startpaused )
	{
		if ( !stream )
			return -1;

		ScopedAudioLock oLock;

		StopStreamChannel( stream );

		Channel* pChannel = StartChannel( channel );

		if ( !pChannel )
			return -1;

		const SampleInfo& rInfo = stream->pSubs[ stream->iSub ];

		pChannel->pStream      = stream;
		pChannel->pInfo        = &rInfo;
		pChannel->uiLoop       = stream->uiMode & ( FSOUND_LOOP_NORMAL | FSOUND_LOOP_BIDI );
		pChannel->iFrequency   = rInfo.iFrequency;
		pChannel->b3D          = ( stream->uiMode & FSOUND_HW3D ) != 0;
		pChannel->fMinDistance = rInfo.fMinDistance;
		pChannel->fMaxDistance = rInfo.fMaxDistance;
		pChannel->bPaused      = startpaused != 0;
		pChannel->dPosition    = stream->uiTimeMs * double( rInfo.iFrequency ) / 1000.0;

		SetupVoices( *pChannel, rInfo, 255 );

		stream->iChannel = TINT( pChannel - s_aChannels );
		return MakeHandle( *pChannel );
	}

	signed char F_API FSOUND_Stream_Stop( FSOUND_STREAM* stream )
	{
		if ( !stream )
			return 0;

		ScopedAudioLock oLock;

		StopStreamChannel( stream );
		stream->uiTimeMs = 0;

		return 1;
	}

	signed char F_API FSOUND_Stream_Close( FSOUND_STREAM* stream )
	{
		if ( !stream )
			return 0;

		ScopedAudioLock oLock;

		StopStreamChannel( stream );

#ifdef TOSHI_SKU_SWITCH
		// The reader thread frees it (it may be reading for it now)
		if ( stream->pReadAhead )
		{
			stream->pReadAhead->bClosed.store( TTRUE, std::memory_order_release );
			return 1;
		}
#endif

		if ( stream->pFile )
			stream->pFile->Destroy();

		if ( stream->pMemory )
			TFree( stream->pMemory );

		TFree( stream->pSubs );
		delete stream;

		return 1;
	}

	signed char F_API FSOUND_Stream_SetMode( FSOUND_STREAM* stream, unsigned int mode )
	{
		if ( !stream )
			return 0;

		ScopedAudioLock oLock;

		stream->uiMode = mode;

		// The game sets it after playing the stream paused
		if ( Channel* pChannel = GetStreamChannel( stream ) )
		{
			pChannel->uiLoop = mode & ( FSOUND_LOOP_NORMAL | FSOUND_LOOP_BIDI );
			pChannel->b3D    = ( mode & FSOUND_HW3D ) != 0;
		}

		return 1;
	}

	unsigned int F_API FSOUND_Stream_GetMode( FSOUND_STREAM* stream ) { return stream ? stream->uiMode : 0; }
	signed char F_API FSOUND_Stream_SetBufferSize( int ms ) { return 1; }
	int F_API FSOUND_Stream_GetOpenState( FSOUND_STREAM* stream ) { return stream ? 0 : -3; }
	int F_API FSOUND_Stream_GetNumSubStreams( FSOUND_STREAM* stream ) { return stream ? stream->iNumSubs : 0; }

	int F_API FSOUND_Stream_GetLengthMs( FSOUND_STREAM* stream )
	{
		if ( !stream )
			return 0;

		const SampleInfo& rInfo = stream->pSubs[ stream->iSub ];
		return TINT( 1000.0 * rInfo.uiLength / rInfo.iFrequency );
	}

	int F_API FSOUND_Stream_GetTime( FSOUND_STREAM* stream )
	{
		if ( !stream )
			return 0;

		ScopedAudioLock oLock;

		if ( Channel* pChannel = GetStreamChannel( stream ) )
			return TINT( TMath::Min( pChannel->dPosition, double( pChannel->pInfo->uiLength ) ) * 1000.0 / pChannel->pInfo->iFrequency );

		return stream->uiTimeMs;
	}

	signed char F_API FSOUND_Stream_SetTime( FSOUND_STREAM* stream, int ms )
	{
		if ( !stream )
			return 0;

		ScopedAudioLock oLock;

		stream->uiTimeMs = ms;

		if ( Channel* pChannel = GetStreamChannel( stream ) )
			pChannel->dPosition = ms * double( pChannel->pInfo->iFrequency ) / 1000.0;

		return 1;
	}

	signed char F_API FSOUND_Stream_SetSubStream( FSOUND_STREAM* stream, int index )
	{
		if ( !stream || index < 0 || index >= stream->iNumSubs )
			return 0;

		ScopedAudioLock oLock;

		stream->iSub         = index;
		stream->uiTimeMs     = 0;
		stream->iCachedBlock = -1;

		return 1;
	}
}
