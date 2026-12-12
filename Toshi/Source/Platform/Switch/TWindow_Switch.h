#pragma once
// Barnyard-NX: the Switch window, SDL2 with an OpenGL 3.3 core context (Mesa nouveau). Same interface as TWindow_WASM.
#include "Toshi/TObject.h"
#include "Render/TRenderInterface.h"

struct SDL_Window;

TOSHI_NAMESPACE_START

class TWindow_Switch : public TObject
{
public:
	TDECLARE_CLASS( TWindow_Switch, TObject );

public:
	TWindow_Switch();
	~TWindow_Switch();

	void Update( TFLOAT a_fDeltaTime );

	TBOOL Create( TRenderInterface* a_pRenderer, const TCHAR* a_szTitle );
	void  UnregisterWindowClass();

	TBOOL CreateContext();
	void  DestroyContext();
	void  SwapBuffers();
	TBOOL IsExtensionSupported( const TCHAR* a_szExtension ) const;

	void SetDisplayMode( TUINT a_uiWidth, TUINT a_uiHeight, TBOOL a_bWindowed, TBOOL a_bBorderless );
	void RestoreDisplayMode() {}
	void CenterCursor( TUINT a_uiWidth, TUINT a_uiHeight ) {}

	TBOOL IsDestroyed() const { return TFALSE; }
	TBOOL IsWindowed() const { return TFALSE; }

	static TBOOL IsBackgroundMode() { return TFALSE; }
	static TBOOL IsNoPauseMode() { return TFALSE; }
	static void  SetFocused( TBOOL a_bFocused ) {}
	static void  Dev_SetKeepRunning( TBOOL a_bKeepRunning ) {}

	// Size of the screen in the current mode: 1920x1080 docked, 1280x720 handheld
	static void GetScreenSize( TINT& a_riWidth, TINT& a_riHeight );
	static void GetPageSize( TINT& a_riWidth, TINT& a_riHeight ) { GetScreenSize( a_riWidth, a_riHeight ); }

private:
	SDL_Window* m_pWindow;
	void*       m_pContext;
	TUINT       m_uiWidth;
	TUINT       m_uiHeight;
};

TOSHI_NAMESPACE_END
