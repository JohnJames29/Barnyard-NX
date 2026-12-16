#include "pch.h"
#include "ASwitchGraphics.h"
#include "GUI/AGUI2.h"
#include "GUI/AGUI2TextBox.h"
#include "GUI/AGUI2Style.h"
#include "GUI/T2GUIFontManager.h"

#include <Platform/GL/TRenderInterface_GL.h>
#include <Platform/Switch/TSwitch.h>

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <chrono>

#include <Core/TMemoryDebugOn.h>

TOSHI_NAMESPACE_USING

namespace SwitchGraphics
{

static Settings s_oSettings;
static Settings s_oApplied;
static TBOOL    s_bApplied = TFALSE;

TBOOL Settings::operator==( const Settings& a_rOther ) const
{
	return iFrameRate == a_rOther.iFrameRate && bFPSCounter == a_rOther.bFPSCounter && iRenderDistance == a_rOther.iRenderDistance &&
	    bHighDetailGrass == a_rOther.bHighDetailGrass && iResolution == a_rOther.iResolution && iAnisotropy == a_rOther.iAnisotropy &&
	    iMSAA == a_rOther.iMSAA;
}

Settings& Get()
{
	return s_oSettings;
}

const Settings& GetApplied()
{
	return s_oApplied;
}

Settings GetPreset( PRESET a_ePreset, const Settings& a_rBase )
{
	Settings oPreset;
	oPreset.iFrameRate  = a_rBase.iFrameRate;
	oPreset.bFPSCounter = a_rBase.bFPSCounter;

	switch ( a_ePreset )
	{
		case PRESET_PERFORMANCE:
			oPreset.iRenderDistance  = 75;
			oPreset.bHighDetailGrass = TFALSE;
			oPreset.iResolution      = 83;
			break;
		case PRESET_ENHANCED:
			oPreset.iRenderDistance = 150;
			oPreset.iAnisotropy     = IsAnisotropySupported( 16 ) ? 16 : 1;
			oPreset.iMSAA           = IsMSAASupported( 4 ) ? 4 : 0;
			break;
		default:
			break;
	}

	return oPreset;
}

PRESET FindPreset( const Settings& a_rSettings )
{
	for ( TINT i = 0; i < PRESET_CUSTOM; i++ )
	{
		if ( GetPreset( PRESET( i ), a_rSettings ) == a_rSettings )
			return PRESET( i );
	}

	return PRESET_CUSTOM;
}

template <TINT N>
static TBOOL IsOneOf( TINT a_iValue, const TINT ( &a_rValues )[ N ] )
{
	for ( TINT i = 0; i < N; i++ )
		if ( a_rValues[ i ] == a_iValue ) return TTRUE;

	return TFALSE;
}

static void GetPath( TCHAR* a_szPath, size_t a_uiSize )
{
	snprintf( a_szPath, a_uiSize, "%s/graphics.ini", Switch_GetWriteRoot() );
}

void Load()
{
	s_oSettings = Settings();

	TCHAR szPath[ 256 ];
	GetPath( szPath, sizeof( szPath ) );

	FILE* pFile = fopen( szPath, "r" );

	if ( pFile )
	{
		Settings oDefault;
		TCHAR    szLine[ 128 ];

		while ( fgets( szLine, sizeof( szLine ), pFile ) )
		{
			TCHAR* pEquals = strchr( szLine, '=' );
			if ( !pEquals ) continue;

			*pEquals         = '\0';
			const TINT iValue = atoi( pEquals + 1 );

			// Unknown keys and values outside the menu's lists are ignored (the default stays)
			if ( !strcmp( szLine, "framerate" ) && IsOneOf( iValue, FRAME_RATES ) ) s_oSettings.iFrameRate = iValue;
			else if ( !strcmp( szLine, "fpscounter" ) ) s_oSettings.bFPSCounter = iValue != 0;
			else if ( !strcmp( szLine, "renderdistance" ) && IsOneOf( iValue, RENDER_DISTANCES ) ) s_oSettings.iRenderDistance = iValue;
			else if ( !strcmp( szLine, "grass" ) ) s_oSettings.bHighDetailGrass = iValue != 0;
			else if ( !strcmp( szLine, "resolution" ) && IsOneOf( iValue, RESOLUTIONS ) ) s_oSettings.iResolution = iValue;
			else if ( !strcmp( szLine, "anisotropy" ) && IsOneOf( iValue, ANISOTROPIES ) ) s_oSettings.iAnisotropy = iValue;
			else if ( !strcmp( szLine, "msaa" ) && IsOneOf( iValue, MSAA_SAMPLES ) ) s_oSettings.iMSAA = iValue;
		}

		fclose( pFile );
	}

	Switch_LogDiagnostic( "graphics", "Settings %s: %d FPS, counter %d, distance %d%%, grass %d, resolution %d%%, AF %dx, MSAA %d\n",
	                      pFile ? "loaded" : "default", s_oSettings.iFrameRate, s_oSettings.bFPSCounter, s_oSettings.iRenderDistance,
	                      s_oSettings.bHighDetailGrass, s_oSettings.iResolution, s_oSettings.iAnisotropy, s_oSettings.iMSAA );

	// The render distance and the grass detail are read when the world loads
	s_oApplied = s_oSettings;
}

TBOOL Save()
{
	TCHAR szPath[ 256 ];
	GetPath( szPath, sizeof( szPath ) );

	FILE* pFile = fopen( szPath, "w" );

	if ( !pFile )
	{
		Switch_LogDiagnostic( "warning", "Couldn't write %s\n", szPath );
		return TFALSE;
	}

	fprintf( pFile, "framerate=%d\nfpscounter=%d\nrenderdistance=%d\ngrass=%d\nresolution=%d\nanisotropy=%d\nmsaa=%d\n",
	         s_oSettings.iFrameRate, s_oSettings.bFPSCounter, s_oSettings.iRenderDistance, s_oSettings.bHighDetailGrass,
	         s_oSettings.iResolution, s_oSettings.iAnisotropy, s_oSettings.iMSAA );
	fclose( pFile );
	return TTRUE;
}

static TRenderGLInterface* GetRenderer()
{
	return TSTATICCAST( TRenderGLInterface, TRenderInterface::GetSingleton() );
}

TBOOL IsAnisotropySupported( TINT a_iAnisotropy )
{
	return a_iAnisotropy <= 1 || ( GetRenderer() && a_iAnisotropy <= GetRenderer()->GetMaxAnisotropy() );
}

TBOOL IsMSAASupported( TINT a_iSamples )
{
	return a_iSamples <= 1 || ( GetRenderer() && a_iSamples <= GetRenderer()->GetMaxSamples() );
}

void Apply()
{
	TRenderGLInterface* pRenderer = GetRenderer();
	if ( !pRenderer ) return;

	Switch_SetSwapInterval( s_oSettings.iFrameRate >= 60 ? 1 : 2 );
	// 67% and 83% are 2/3 and 5/6: 1280x720 and 1600x900 docked, 854x480 and 1066x600 handheld
	const TINT iNum = s_oSettings.iResolution == 67 ? 2 : s_oSettings.iResolution == 83 ? 5 : 1;
	const TINT iDen = s_oSettings.iResolution == 67 ? 3 : s_oSettings.iResolution == 83 ? 6 : 1;
	pRenderer->SetSceneTargetSettings( iNum, iDen, s_oSettings.iMSAA );
	pRenderer->SetAnisotropy( s_oSettings.iAnisotropy );

	s_oApplied.iFrameRate  = s_oSettings.iFrameRate;
	s_oApplied.bFPSCounter = s_oSettings.bFPSCounter;
	s_oApplied.iResolution = s_oSettings.iResolution;
	s_oApplied.iAnisotropy = s_oSettings.iAnisotropy;
	s_oApplied.iMSAA       = s_oSettings.iMSAA;
	s_bApplied             = TTRUE;
}

void BeginScene()
{
	if ( !s_bApplied ) Apply();

	if ( TRenderGLInterface* pRenderer = GetRenderer() )
		pRenderer->BeginSceneTarget();
}

void EndScene()
{
	if ( TRenderGLInterface* pRenderer = GetRenderer() )
		pRenderer->EndSceneTarget();
}

//-----------------------------------------------------------------------------
// FPS counter: frames presented over the last half second, at the top of the screen over everything else
//-----------------------------------------------------------------------------

static AGUI2TextBox* s_pFPSText = TNULL;

void UpdateFPSCounter()
{
	using Clock = std::chrono::steady_clock;
	static Clock::time_point s_oStart  = Clock::now();
	static TINT              s_iFrames = 0;
	static TINT              s_iShown  = -1;
	static TINT              s_iFPS    = 0;

	s_iFrames++;
	const TFLOAT fElapsed = std::chrono::duration<TFLOAT>( Clock::now() - s_oStart ).count();

	if ( fElapsed >= 0.5f )
	{
		s_iFPS    = TINT( s_iFrames / fElapsed + 0.5f );
		s_iFrames = 0;
		s_oStart  = Clock::now();
	}

	if ( !AGUI2::IsSingletonCreated() || !AGUI2::GetRootElement() )
		return;

	if ( !s_oSettings.bFPSCounter )
	{
		if ( s_pFPSText ) s_pFPSText->Hide();
		return;
	}

	if ( !s_pFPSText )
	{
		T2GUIFont* pFont = T2GUIFontManager::FindFont( AGUI2STYLE_FONT_SECONDARY );
		if ( !pFont ) return;

		s_pFPSText = new AGUI2TextBox();
		s_pFPSText->Create( pFont, pFont->GetTextWidth( L"000 FPS", 1.0f ) * 1.2f );
		s_pFPSText->SetColour( AGUI2STYLE_COLOR_PRIMARY );
		s_pFPSText->SetShadow( TTRUE, 0xa0000000 );
		s_pFPSText->SetShadowOffset( 3.0f, 3.0f );
		// Top centre: the clock and the coin counter use the corners
		s_pFPSText->SetAttachment( T2GUIATTACHMENT_TOPCENTER, T2GUIATTACHMENT_TOPCENTER );
		s_pFPSText->SetTransform( 0.0f, 12.0f );
		s_iShown = -1;
	}

	// Kept the last child of the root, drawn over menus and loading screens
	s_pFPSText->RemoveSelf();
	AGUI2::GetRootElement()->AddChildTail( *s_pFPSText );
	s_pFPSText->Show();

	if ( s_iShown != s_iFPS )
	{
		static TWCHAR wszText[ 16 ]; // the text box keeps the pointer
		TStringManager::String16Format( wszText, TARRAYSIZE( wszText ), L"%d FPS", s_iFPS );
		s_pFPSText->SetText( wszText );
		s_iShown = s_iFPS;
	}
}

} // namespace SwitchGraphics
