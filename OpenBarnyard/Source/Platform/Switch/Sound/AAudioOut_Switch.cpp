// Barnyard-NX: the Switch's audio output. The FMOD 3 player of Platform/WASM mixes 44.1 kHz stereo into a ring
// buffer and keeps a lead over the reader; on the web the page's AudioWorklet reads it, here an SDL audio callback
// (audren) does. The reader position tells the mixer how much to mix, so the mixer follows the hardware clock.
#include "pch.h"
#include "Platform/WASM/AEmscriptenShim.h"

#include <SDL2/SDL.h>

extern "C" float*        WASM_GetAudioRing();
extern "C" volatile int* WASM_GetAudioWrite();
extern "C" volatile int* WASM_GetAudioRead();

static constexpr int RING_FRAMES = 8192; // must match AFMOD_WASM.cpp

static int s_iUnderruns;

static void AudioCallback( void*, Uint8* a_pStream, int a_iBytes )
{
	float*        pRing   = WASM_GetAudioRing();
	volatile int* pWrite  = WASM_GetAudioWrite();
	volatile int* pRead   = WASM_GetAudioRead();
	float*        pOut    = (float*)a_pStream;
	const int     iFrames = a_iBytes / int( sizeof( float ) * 2 );

	int iRead = __atomic_load_n( pRead, __ATOMIC_ACQUIRE );
	if ( iRead < 0 ) iRead = __atomic_load_n( pWrite, __ATOMIC_ACQUIRE );

	const int iWrite     = __atomic_load_n( pWrite, __ATOMIC_ACQUIRE );
	int       iAvailable = ( iWrite - iRead ) & 0x7FFFFFFF;
	// The reader fell behind a whole ring (a long stall while loading): start over at the writer, or the reader
	// never moves again and the output stays silent
	if ( iAvailable > RING_FRAMES )
	{
		iRead      = iWrite;
		iAvailable = 0;
	}

	const int iCopy = iAvailable < iFrames ? iAvailable : iFrames;

	for ( int i = 0; i < iCopy; i++ )
	{
		const int iAt      = ( iRead + i ) & ( RING_FRAMES - 1 );
		pOut[ i * 2 + 0 ] = pRing[ iAt * 2 + 0 ];
		pOut[ i * 2 + 1 ] = pRing[ iAt * 2 + 1 ];
	}

	if ( iCopy < iFrames )
	{
		SDL_memset( pOut + iCopy * 2, 0, ( iFrames - iCopy ) * sizeof( float ) * 2 );
		if ( iAvailable == 0 || iCopy < iFrames ) s_iUnderruns++;
	}

	__atomic_store_n( pRead, ( iRead + iCopy ) & 0x7FFFFFFF, __ATOMIC_RELEASE );

}

void Posix_AudioOutputStart()
{
	if ( SDL_InitSubSystem( SDL_INIT_AUDIO ) != 0 )
	{
		TERROR( "AAudioOut_Switch: SDL audio failed: %s\n", SDL_GetError() );
		return;
	}

	SDL_AudioSpec oWanted = {};
	oWanted.freq          = 44100;
	oWanted.format        = AUDIO_F32SYS;
	oWanted.channels      = 2;
	oWanted.samples       = 1024;
	oWanted.callback      = AudioCallback;

	SDL_AudioSpec     oHave;
	SDL_AudioDeviceID uiDevice = SDL_OpenAudioDevice( TNULL, 0, &oWanted, &oHave, 0 );

	if ( !uiDevice )
	{
		TERROR( "AAudioOut_Switch: SDL_OpenAudioDevice failed: %s\n", SDL_GetError() );
		return;
	}

	TINFO( "AAudioOut_Switch: %d Hz, %d channels, %d frames per callback\n", oHave.freq, oHave.channels, oHave.samples );
	SDL_PauseAudioDevice( uiDevice, 0 );
}

int Switch_GetAudioUnderruns()
{
	return s_iUnderruns;
}
