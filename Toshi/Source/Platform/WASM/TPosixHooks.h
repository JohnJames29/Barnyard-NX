#pragma once
// Barnyard-NX: what the shared POSIX platform code (this folder) needs from the platform it runs on.
// WASM implements them in TPlatform_WASM.cpp, the Switch in Platform/Switch.


// Blocks while *a_pAddress == a_iValue (may return spuriously), wakes one waiter
void Posix_FutexWait( volatile TINT32* a_pAddress, TINT32 a_iValue );
void Posix_FutexWake( volatile TINT32* a_pAddress );
