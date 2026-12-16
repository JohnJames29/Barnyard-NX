#include "ToshiPCH.h"
#include "TWindow_Switch.h"
#include "TSwitch.h"

#include <switch.h>
#include <SDL2/SDL.h>
#ifndef BNX_DEKO3D
#  include <glad/glad.h>
#endif

//-----------------------------------------------------------------------------
// Enables memory debugging.
// Note: Should be the last include!
//-----------------------------------------------------------------------------
#include "Core/TMemoryDebugOn.h"

void Switch_UpdatePads();
#ifndef BNX_DEKO3D
void Switch_ShowLegalNotice( SDL_Window* a_pWindow, int a_iWidth, int a_iHeight );
#endif

// Barnyard-NX: the swap interval the graphics options choose, applied after the next present
static int  s_iSwapInterval        = BNX_SWAP_INTERVAL;
static bool s_bSwapIntervalChanged = false;

int Switch_GetSwapInterval()
{
	return s_iSwapInterval;
}

void Switch_SetSwapInterval( int a_iInterval )
{
	if ( a_iInterval < 1 || a_iInterval > 2 || a_iInterval == s_iSwapInterval )
		return;

	s_iSwapInterval        = a_iInterval;
	s_bSwapIntervalChanged = true;
}

// The deko3d renderer applies a changed swap interval after its next present; 0 when it didn't change
int Switch_TakeSwapIntervalChange()
{
	if ( !s_bSwapIntervalChanged )
		return 0;

	s_bSwapIntervalChanged = false;
	return s_iSwapInterval;
}

TOSHI_NAMESPACE_START

TDEFINE_CLASS( TWindow_Switch );

TWindow_Switch::TWindow_Switch()
{
	m_pWindow  = TNULL;
	m_pContext = TNULL;
	GetScreenSize( *(TINT*)&m_uiWidth, *(TINT*)&m_uiHeight );
}

TWindow_Switch::~TWindow_Switch()
{
	DestroyContext();
}

void TWindow_Switch::GetScreenSize( TINT& a_riWidth, TINT& a_riHeight )
{
	// Barnyard-NX: native resolution of the current mode, 1920x1080 docked and 1280x720 handheld. The game follows
	// docking and undocking at the start of a frame (AApplication::OnUpdate -> ARenderer::ChangeDisplay).
	// The default display resolution is asked from the system (libnx caches the operation mode until the applet
	// message about it is processed, and Ryujinx doesn't send that message), but only when it may have changed: at
	// the first call, when the system signals its change event, and when the cached operation mode changes. Asked
	// every frame, the request blocked the main thread about 10 ms every seventh frame on the console (2026-12-16).
	static TBOOL s_bInitialised = TFALSE;
	static TBOOL s_bHaveEvent   = TFALSE;
	static Event s_oChangeEvent;
	static s32   s_iWidth = 0, s_iHeight = 0;
	static AppletOperationMode s_eMode;

	const AppletOperationMode eMode = appletGetOperationMode();
	TBOOL                     bAsk  = !s_bInitialised || eMode != s_eMode || !s_bHaveEvent;

	if ( !s_bInitialised )
	{
		s_bInitialised = TTRUE;
		s_bHaveEvent   = R_SUCCEEDED( appletGetDefaultDisplayResolutionChangeEvent( &s_oChangeEvent ) );
	}
	else if ( s_bHaveEvent && R_SUCCEEDED( eventWait( &s_oChangeEvent, 0 ) ) )
	{
		eventClear( &s_oChangeEvent );
		bAsk = TTRUE;
	}

	s_eMode = eMode;

	if ( bAsk )
	{
		s32 iWidth = 0, iHeight = 0;
		if ( R_SUCCEEDED( appletGetDefaultDisplayResolution( &iWidth, &iHeight ) ) && iWidth > 0 && iHeight > 0 )
		{
			s_iWidth  = iWidth;
			s_iHeight = iHeight;
		}
		else
			s_iWidth = s_iHeight = 0;
	}

	if ( s_iWidth > 0 )
	{
		a_riWidth  = s_iWidth;
		a_riHeight = s_iHeight;
		return;
	}

	const TBOOL bDocked = eMode == AppletOperationMode_Console;
	a_riWidth           = bDocked ? 1920 : 1280;
	a_riHeight          = bDocked ? 1080 : 720;
}

void TWindow_Switch::Update( TFLOAT a_fDeltaTime )
{
	// The input reads SDL's state, the applet messages go through SDL too
	SDL_PumpEvents();

	// The main loop reads the pads when a frame starts; loading screens render without it
	if ( !Switch_PadsPolledThisFrame() )
		Switch_UpdatePads();
}

TBOOL TWindow_Switch::Create( TRenderInterface* a_pRenderer, const TCHAR* a_szTitle )
{
	if ( SDL_InitSubSystem( SDL_INIT_VIDEO ) != 0 )
	{
		TERROR( "TWindow_Switch: SDL_InitSubSystem failed: %s\n", SDL_GetError() );
		return TFALSE;
	}

	return TTRUE;
}

void TWindow_Switch::UnregisterWindowClass()
{
}

TBOOL TWindow_Switch::CreateContext()
{
#ifdef BNX_DEKO3D
	// deko3d draws to the default native window itself (TRenderInterface_DK.cpp), SDL only gives the input
	Switch_LogDiagnostic( "startup", "deko3d renderer, %ux%u, swap interval %d\n", m_uiWidth, m_uiHeight, Switch_GetSwapInterval() );
	return TTRUE;
#else
	SDL_GL_SetAttribute( SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE );
	SDL_GL_SetAttribute( SDL_GL_CONTEXT_MAJOR_VERSION, 3 );
	SDL_GL_SetAttribute( SDL_GL_CONTEXT_MINOR_VERSION, 3 );
	SDL_GL_SetAttribute( SDL_GL_RED_SIZE, 8 );
	SDL_GL_SetAttribute( SDL_GL_GREEN_SIZE, 8 );
	SDL_GL_SetAttribute( SDL_GL_BLUE_SIZE, 8 );
	SDL_GL_SetAttribute( SDL_GL_ALPHA_SIZE, 8 );
	SDL_GL_SetAttribute( SDL_GL_DEPTH_SIZE, 24 );
	SDL_GL_SetAttribute( SDL_GL_STENCIL_SIZE, 8 );
	SDL_GL_SetAttribute( SDL_GL_DOUBLEBUFFER, 1 );

	m_pWindow = SDL_CreateWindow( "Barnyard-NX", 0, 0, m_uiWidth, m_uiHeight, SDL_WINDOW_OPENGL );

	if ( !m_pWindow )
	{
		TERROR( "TWindow_Switch: SDL_CreateWindow failed: %s\n", SDL_GetError() );
		return TFALSE;
	}

	m_pContext = SDL_GL_CreateContext( m_pWindow );

	if ( !m_pContext || !gladLoadGLLoader( SDL_GL_GetProcAddress ) )
	{
		TERROR( "TWindow_Switch: couldn't create an OpenGL 3.3 core context: %s\n", SDL_GetError() );
		return TFALSE;
	}

	// Barnyard-NX: the target is a stable 30 FPS (docs/performance.md). A swap interval of 2 shows every frame for two
	// 60 Hz vertical blanks, so frames are paced evenly at 33.3 ms; the game itself runs on real elapsed time
	const TINT iSwapInterval   = Switch_GetSwapInterval();
	const TINT iSwapResult     = SDL_GL_SetSwapInterval( iSwapInterval );
	const TINT iAppliedInterval = SDL_GL_GetSwapInterval();

	Switch_LogDiagnostic( "startup", "OpenGL %s, %s, %ux%u, swap interval %d (requested %d, result %d)\n", glGetString( GL_RENDERER ), glGetString( GL_VERSION ), m_uiWidth, m_uiHeight, iAppliedInterval, iSwapInterval, iSwapResult );

	// Barnyard-NX: legal notice splash before the original intros (once per launch)
	static TBOOL s_bLegalNoticeShown = TFALSE;
	if ( !s_bLegalNoticeShown )
	{
		s_bLegalNoticeShown = TTRUE;
		Switch_ShowLegalNotice( m_pWindow, TINT( m_uiWidth ), TINT( m_uiHeight ) );
	}

	return TTRUE;
#endif
}

void TWindow_Switch::DestroyContext()
{
	if ( m_pContext )
	{
		SDL_GL_DeleteContext( m_pContext );
		m_pContext = TNULL;
	}

	if ( m_pWindow )
	{
		SDL_DestroyWindow( m_pWindow );
		m_pWindow = TNULL;
	}
}

void TWindow_Switch::SwapBuffers()
{
#ifndef BNX_DEKO3D
	SDL_GL_SwapWindow( m_pWindow );

	// Barnyard-NX: a frame rate limit changed by the graphics options
	if ( s_bSwapIntervalChanged )
	{
		s_bSwapIntervalChanged = false;
		const int iResult      = SDL_GL_SetSwapInterval( s_iSwapInterval );

		// The EGL surface may keep the interval it was made with: set it on the native window too (SDL draws to the
		// default one)
		nwindowSetSwapInterval( nwindowGetDefault(), u32( s_iSwapInterval ) );
		Switch_LogDiagnostic( "display", "Swap interval %d (result %d, applied %d)\n", s_iSwapInterval, iResult, SDL_GL_GetSwapInterval() );
	}
#endif
}

TBOOL TWindow_Switch::IsExtensionSupported( const TCHAR* a_szExtension ) const
{
#ifdef BNX_DEKO3D
	return TFALSE;
#else
	return SDL_GL_ExtensionSupported( a_szExtension );
#endif
}

void TWindow_Switch::SetDisplayMode( TUINT a_uiWidth, TUINT a_uiHeight, TBOOL a_bWindowed, TBOOL a_bBorderless )
{
	// The game asks for its options' resolution, the Switch always renders at the screen's
	TINT iWidth, iHeight;
	GetScreenSize( iWidth, iHeight );
	m_uiWidth  = iWidth;
	m_uiHeight = iHeight;

	if ( m_pWindow )
		SDL_SetWindowSize( m_pWindow, iWidth, iHeight );
}

TOSHI_NAMESPACE_END
