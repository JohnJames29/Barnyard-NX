#pragma once
// Barnyard-NX: lets the portable parts of this folder (the FMOD 3 player and the Bink decoder) build without
// emscripten. The platform provides the audio output that reads the mixer's ring (WASM_GetAudioRing...).
#include <chrono>

#define EMSCRIPTEN_KEEPALIVE

inline double emscripten_get_now()
{
	return std::chrono::duration<double, std::milli>( std::chrono::steady_clock::now().time_since_epoch() ).count();
}

// Starts the platform's audio output, called once by FSOUND_Init
void Posix_AudioOutputStart();
