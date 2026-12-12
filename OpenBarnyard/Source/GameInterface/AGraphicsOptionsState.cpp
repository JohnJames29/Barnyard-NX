#include "pch.h"
#ifdef TOSHI_SKU_SWITCH
#  include "AGraphicsOptionsState.h"
#  include "AGameStateController.h"
#  include "Sound/ASoundManager.h"
#  include "SoundBank/ui.h"
#  include "GUI/T2GUIFontManager.h"
#  include "Locale/ALocaleManager.h"
#  include "GUI/AGUI2.h"
#  include "HUD/AHudManager.h"
#  include "HUD/AMenuNavHudElement.h"

#  include <stdio.h>

#  include <Core/TMemoryDebugOn.h>

TOSHI_NAMESPACE_USING

TDEFINE_CLASS( AGraphicsOptionsState );

using namespace SwitchGraphics;

//-----------------------------------------------------------------------------
// Texts. The game's string table has none of these, so like the language screen the menu has its own, in every
// language the game ships (English, German, Italian, Spanish, French, Dutch).
//-----------------------------------------------------------------------------

enum TEXT
{
	TEXT_TITLE,
	TEXT_PRESET,
	TEXT_FRAMERATE,
	TEXT_FPSCOUNTER,
	TEXT_RENDERDISTANCE,
	TEXT_GRASS,
	TEXT_RESOLUTION,
	TEXT_ANISOTROPY,
	TEXT_MSAA,
	TEXT_RESTOREDEFAULTS,
	TEXT_HIGH,
	TEXT_LOW,
	TEXT_PERFORMANCE,
	TEXT_ORIGINAL,
	TEXT_ENHANCED,
	TEXT_CUSTOM,
	TEXT_HINT,
	TEXT_OFF,
	TEXT_ON,
	TEXT_NUMOF
};

// clang-format off
static const TWCHAR* const s_aTexts[][ TEXT_NUMOF ] = {
	{ // English
		L"Graphics", L"Preset", L"Frame rate limit", L"FPS counter", L"Render distance", L"Grass detail", L"Internal resolution",
		L"Texture filtering", L"Anti-aliasing", L"Restore Defaults", L"High", L"Low", L"Performance", L"Original", L"Enhanced", L"Custom",
		L"Render distance and grass detail change the next time a game is loaded.",
		L"Off", L"On"
	},
	{ // German
		L"Grafik", L"Voreinstellung", L"Bildratenlimit", L"FPS-Anzeige", L"Sichtweite", L"Grasdetails", L"Interne Auflösung",
		L"Texturfilterung", L"Kantenglättung", L"Standardwerte", L"Hoch", L"Niedrig", L"Leistung", L"Original", L"Verbessert", L"Benutzerdefiniert",
		L"Sichtweite und Grasdetails ändern sich, wenn ein Spiel geladen wird.",
		L"Aus", L"An"
	},
	{ // Italian
		L"Grafica", L"Preimpostazione", L"Limite FPS", L"Contatore FPS", L"Distanza visiva", L"Dettaglio erba", L"Risoluzione interna",
		L"Filtro texture", L"Anti-aliasing", L"Valori predefiniti", L"Alto", L"Basso", L"Prestazioni", L"Originale", L"Migliorata", L"Personalizzata",
		L"Distanza visiva e dettaglio erba cambiano al caricamento di una partita.",
		L"Disattivo", L"Attivo"
	},
	{ // Spanish
		L"Gráficos", L"Preajuste", L"Límite de FPS", L"Contador de FPS", L"Distancia de dibujado", L"Detalle de hierba", L"Resolución interna",
		L"Filtrado de texturas", L"Antialiasing", L"Restablecer valores", L"Alto", L"Bajo", L"Rendimiento", L"Original", L"Mejorada", L"Personalizada",
		L"La distancia de dibujado y el detalle de hierba cambian al cargar una partida.",
		L"Desactivado", L"Activado"
	},
	{ // French
		L"Graphismes", L"Préréglage", L"Limite de FPS", L"Compteur de FPS", L"Distance d'affichage", L"Détail de l'herbe", L"Résolution interne",
		L"Filtrage des textures", L"Anticrénelage", L"Rétablir par défaut", L"Élevé", L"Faible", L"Performances", L"Original", L"Amélioré", L"Personnalisé",
		L"La distance d'affichage et le détail de l'herbe changent au chargement d'une partie.",
		L"Désactivé", L"Activé"
	},
	{ // Dutch
		L"Beeld", L"Voorinstelling", L"FPS-limiet", L"FPS-teller", L"Kijkafstand", L"Grasdetail", L"Interne resolutie",
		L"Textuurfiltering", L"Anti-aliasing", L"Standaard herstellen", L"Hoog", L"Laag", L"Prestaties", L"Origineel", L"Verbeterd", L"Aangepast",
		L"Kijkafstand en grasdetail veranderen wanneer een spel wordt geladen.",
		L"Uit", L"Aan"
	},
};
// clang-format on

static const TWCHAR* GetText( TEXT a_eText )
{
	TINT iTable = 0;

	switch ( g_pLocaleManager->GetLanguage() )
	{
		case ALocaleManager::Lang_German: iTable = 1; break;
		case ALocaleManager::Lang_Italian: iTable = 2; break;
		case ALocaleManager::Lang_Spanish: iTable = 3; break;
		case ALocaleManager::Lang_French: iTable = 4; break;
		case ALocaleManager::Lang_Netherlandic: iTable = 5; break;
		default: break;
	}

	return s_aTexts[ iTable ][ a_eText ];
}


const TWCHAR* AGraphicsOptionsState::GetTitle()
{
	return GetText( TEXT_TITLE );
}

//-----------------------------------------------------------------------------

AGraphicsOptionsState::AGraphicsOptionsState()
{
	m_oSettings = SwitchGraphics::Get();
}

AGraphicsOptionsState::~AGraphicsOptionsState()
{
}

// Moves a_iValue to the next/previous value of a_rValues that a_fnSupported accepts
template <TINT N, typename FN>
static TINT StepValue( TINT a_iValue, const TINT ( &a_rValues )[ N ], TINT a_iDirection, FN a_fnSupported )
{
	TINT iIndex = 0;
	for ( TINT i = 0; i < N; i++ )
		if ( a_rValues[ i ] == a_iValue ) iIndex = i;

	for ( TINT i = iIndex + a_iDirection; i >= 0 && i < N; i += a_iDirection )
		if ( a_fnSupported( a_rValues[ i ] ) ) return a_rValues[ i ];

	return a_iValue;
}

template <TINT N>
static TINT StepValue( TINT a_iValue, const TINT ( &a_rValues )[ N ], TINT a_iDirection )
{
	return StepValue( a_iValue, a_rValues, a_iDirection, []( TINT ) { return TTRUE; } );
}

void AGraphicsOptionsState::Step( TINT a_iRow, TINT a_iDirection )
{
	Settings& rSettings = m_oSettings;

	switch ( a_iRow )
	{
		case ROW_PRESET:
		{
			const PRESET eCurrent = FindPreset( rSettings );
			TINT         iNext;

			if ( eCurrent == PRESET_CUSTOM )
				iNext = ( a_iDirection > 0 ) ? PRESET_PERFORMANCE : PRESET_ENHANCED;
			else
				iNext = ( eCurrent + a_iDirection + PRESET_CUSTOM ) % PRESET_CUSTOM;

			rSettings = GetPreset( PRESET( iNext ), rSettings );
			break;
		}
		case ROW_FRAMERATE: rSettings.iFrameRate = StepValue( rSettings.iFrameRate, FRAME_RATES, a_iDirection ); break;
		case ROW_FPSCOUNTER: rSettings.bFPSCounter = !rSettings.bFPSCounter; break;
		case ROW_RENDERDISTANCE: rSettings.iRenderDistance = StepValue( rSettings.iRenderDistance, RENDER_DISTANCES, a_iDirection ); break;
		case ROW_GRASS: rSettings.bHighDetailGrass = !rSettings.bHighDetailGrass; break;
		case ROW_RESOLUTION: rSettings.iResolution = StepValue( rSettings.iResolution, RESOLUTIONS, a_iDirection ); break;
		case ROW_ANISOTROPY: rSettings.iAnisotropy = StepValue( rSettings.iAnisotropy, ANISOTROPIES, a_iDirection, IsAnisotropySupported ); break;
		case ROW_MSAA: rSettings.iMSAA = StepValue( rSettings.iMSAA, MSAA_SAMPLES, a_iDirection, IsMSAASupported ); break;
		default: return;
	}

	ASoundManager::GetSingleton()->PlayCue( soundbank::UI_MENUCLICK );
	UpdateValueTexts();
}

const TWCHAR* AGraphicsOptionsState::GetValueText( TINT a_iRow )
{
	const Settings& rSettings = m_oSettings;
	TWCHAR*         wszBuffer = m_aValueTexts[ a_iRow ];
	const size_t    uiSize    = TARRAYSIZE( m_aValueTexts[ a_iRow ] );

	switch ( a_iRow )
	{
		case ROW_PRESET:
			return GetText( TEXT( TEXT_PERFORMANCE + FindPreset( rSettings ) ) );
		case ROW_FRAMERATE:
			TStringManager::String16Format( wszBuffer, TINT( uiSize ), L"%d FPS", rSettings.iFrameRate );
			return wszBuffer;
		case ROW_FPSCOUNTER:
			return GetText( rSettings.bFPSCounter ? TEXT_ON : TEXT_OFF );
		case ROW_RENDERDISTANCE:
			TStringManager::String16Format( wszBuffer, TINT( uiSize ), L"%d%%", rSettings.iRenderDistance );
			return wszBuffer;
		case ROW_GRASS:
			return GetText( rSettings.bHighDetailGrass ? TEXT_HIGH : TEXT_LOW );
		case ROW_RESOLUTION:
		{
			// The height it gives in the current mode (1080 docked, 720 handheld at 100%)
			const TINT iHeight = TINT( TRenderInterface::GetSingleton()->GetCurrentDisplayParams()->uiHeight );
			const TINT iNum    = rSettings.iResolution == 67 ? 2 : rSettings.iResolution == 83 ? 5 : 1;
			const TINT iDen    = rSettings.iResolution == 67 ? 3 : rSettings.iResolution == 83 ? 6 : 1;
			TStringManager::String16Format( wszBuffer, TINT( uiSize ), L"%dp", iHeight * iNum / iDen );
			return wszBuffer;
		}
		case ROW_ANISOTROPY:
			if ( rSettings.iAnisotropy <= 1 ) return GetText( TEXT_OFF );
			TStringManager::String16Format( wszBuffer, TINT( uiSize ), L"%dx", rSettings.iAnisotropy );
			return wszBuffer;
		case ROW_MSAA:
			if ( rSettings.iMSAA <= 1 ) return GetText( TEXT_OFF );
			TStringManager::String16Format( wszBuffer, TINT( uiSize ), L"%dx MSAA", rSettings.iMSAA );
			return wszBuffer;
	}

	return L"";
}

void AGraphicsOptionsState::UpdateValueTexts()
{
	for ( TINT i = 0; i < NUM_SELECTORS; i++ )
		m_aSelectors[ i ].SetText( GetValueText( i ) );
}

TBOOL AGraphicsOptionsState::ProcessInput( const Toshi::TInputInterface::InputEvent* a_pInputEvent )
{
	if ( m_eMenuState == MENUSTATE_MENU_VISIBLE )
	{
		if ( m_oGridMenu.ProcessInputEvent( a_pInputEvent ) )
			return TTRUE;

		for ( TINT i = 0; i < NUM_SELECTORS; i++ )
		{
			if ( m_aSelectors[ i ].ProcessInputEvent( a_pInputEvent ) )
				return TTRUE;
		}
	}

	return BaseClass::ProcessInput( a_pInputEvent );
}

TBOOL AGraphicsOptionsState::ProcessCommand( AInputCommand a_eInputCommand, const Toshi::TInputInterface::InputEvent* a_pInputEvent, TBOOL& a_rStopEvents )
{
	if ( m_eMenuState != MENUSTATE_MENU_VISIBLE )
		return BaseClass::ProcessCommand( a_eInputCommand, a_pInputEvent, a_rStopEvents );

	if ( a_eInputCommand == AInputCommand_Cancel )
	{
		ASoundManager::GetSingleton()->PlayCue( soundbank::UI_MENUBACK );
		m_eMenuState = MENUSTATE_MENU_DISAPPEAR;
		m_bApply     = TFALSE;
		return TTRUE;
	}

	if ( ( a_eInputCommand == AInputCommand_Left || a_eInputCommand == AInputCommand_Right ) && m_iFocusedRow < NUM_SELECTORS )
	{
		Step( m_iFocusedRow, a_eInputCommand == AInputCommand_Right ? 1 : -1 );
		a_pInputEvent->StartRepeat( 0.5f, 0.15f );
		return TTRUE;
	}

	if ( a_eInputCommand != AInputCommand_Left && a_eInputCommand != AInputCommand_Right && m_oGridMenu.ProcessInputCommand( a_eInputCommand, a_pInputEvent ) )
		return TTRUE;

	return BaseClass::ProcessCommand( a_eInputCommand, a_pInputEvent, a_rStopEvents );
}

void AGraphicsOptionsState::UpdateLabelScale( AGUI2MenuGridTextItem& a_rLabel, TFLOAT a_fDeltaTime )
{
	T2GUITransform& rTransform   = a_rLabel.GetTransform();
	TFLOAT          fScaleX      = rTransform.GetScaleX();
	TFLOAT          fScaleY      = rTransform.GetScaleY();
	TVector2        vTranslation = rTransform.GetTranslation();
	rTransform.SetIdentity();

	const TBOOL  bFocused = &a_rLabel == m_oGridMenu.GetFocusedMenuItem();
	const TFLOAT fTarget  = bFocused ? 1.1f : 1.0f;
	const TFLOAT fSpeed   = bFocused ? 10.0f : 20.0f;
	fScaleX               = TMath::LERPClamped( fScaleX, fTarget, a_fDeltaTime * fSpeed );
	fScaleY               = TMath::LERPClamped( fScaleY, fTarget, a_fDeltaTime * fSpeed );

	T2GUITransform oScale;
	oScale.Set( TVector2( fScaleX, 0.0f ), TVector2( 0.0f, fScaleY ), TVector2::VEC_ZERO );
	rTransform.PreMultiply( oScale );
	rTransform.SetTranslation( vTranslation );
}

TBOOL AGraphicsOptionsState::OnUpdate( TFLOAT a_fDeltaTime )
{
	for ( TINT i = 0; i < ROW_NUMOF; i++ )
		UpdateLabelScale( m_aLabels[ i ], a_fDeltaTime );

	m_oGridMenu.Update( a_fDeltaTime );
	return BaseClass::OnUpdate( a_fDeltaTime );
}

void AGraphicsOptionsState::OnInsertion()
{
	T2GUIFont* pFont = T2GUIFontManager::FindFont( AGUI2STYLE_FONT_PRIMARY );

	static const TEXT s_aRowTexts[ ROW_NUMOF ] = {
		TEXT_PRESET, TEXT_FRAMERATE, TEXT_FPSCOUNTER, TEXT_RENDERDISTANCE, TEXT_GRASS, TEXT_RESOLUTION, TEXT_ANISOTROPY, TEXT_MSAA, TEXT_RESTOREDEFAULTS
	};

	// The original calls it with the rows first
	m_oGridMenu.CreateGrid( ROW_NUMOF, 2, 40.0f, 8.0f );
	m_oGridMenu.SetCallbackUserData( this );
	m_oGridMenu.SetFocusSound( soundbank::UI_MENUCLICK );
	m_oGridMenu.SetBackSound( soundbank::UI_MENUBACK );
	m_oGridMenu.SetSelectSound( soundbank::UI_MENUOK );
	m_oGridMenu.BlockActivation( TTRUE );

	m_oGridMenu.SetItemActivationCallback( []( void* a_pUserData, AGUI2MenuGridItem* a_pItem ) {
		AGraphicsOptionsState* pState = TSTATICCAST( AGraphicsOptionsState, a_pUserData );

		if ( pState->m_iFocusedRow == ROW_RESTOREDEFAULTS )
		{
			// The original graphics at 30 FPS without the counter, and the menu stays open
			ASoundManager::GetSingleton()->PlayCue( soundbank::UI_MENUOK );
			pState->m_oSettings = Settings();
			pState->UpdateValueTexts();
			return;
		}

		ASoundManager::GetSingleton()->PlayCue( soundbank::UI_MENUOK );
		pState->m_bApply     = TTRUE;
		pState->m_eMenuState = MENUSTATE_MENU_DISAPPEAR;
	} );

	m_oGridMenu.SetItemFocusCallback( []( void* a_pUserData, AGUI2MenuGridItem* a_pOldFocus, AGUI2MenuGridItem* a_pNewFocus ) {
		if ( a_pNewFocus )
			TSTATICCAST( AGraphicsOptionsState, a_pUserData )->m_iFocusedRow = TSTATICCAST( AGUI2MenuGridTextItem, a_pNewFocus )->GetId();
	} );

	// Labels fit a column narrower than the widest one when a translation is long
	TFLOAT fMaxTextWidth = 0.0f;
	for ( TINT i = 0; i < ROW_NUMOF; i++ )
		fMaxTextWidth = TMath::Max( fMaxTextWidth, pFont->GetTextWidth( GetText( s_aRowTexts[ i ] ), 1.0f ) );

	m_fLabelScale = ( fMaxTextWidth > 420.0f ) ? 420.0f / fMaxTextWidth : 1.0f;
	m_fLabelScale *= 0.8f;

	auto fnArrowFocused = []( void* a_pUserData, TINT a_iSliderID ) {
		AGraphicsOptionsState* pState = TSTATICCAST( AGraphicsOptionsState, a_pUserData );
		pState->m_oGridMenu.SetFocusAt( &pState->m_aLabels[ a_iSliderID ] );
		pState->m_iFocusedRow = a_iSliderID;
	};

	// The widest value, so every selector is as wide and the arrows line up
	const TWCHAR* wszWidestValue = L"Benutzerdefiniert";

	for ( TINT i = 0; i < ROW_NUMOF; i++ )
	{
		AGUI2MenuGridTextItem& rLabel = m_aLabels[ i ];
		const TWCHAR*          wszText = GetText( s_aRowTexts[ i ] );

		rLabel.GetTextBox().SetScale( m_fLabelScale );
		// A little wider than the text so rounding never wraps it
		rLabel.Create( pFont, pFont->GetTextWidth( wszText, m_fLabelScale ) * 1.15f + 8.0f, wszText, 10.0f );
		rLabel.SetFocusedColour( AGUI2STYLE_COLOR_FOCUSED );
		rLabel.SetEnabledColour( AGUI2STYLE_COLOR_SECONDARY );
		rLabel.SetDisabledColour( AGUI2STYLE_COLOR_DISABLED );
		rLabel.SetFocusedScale( 1.0f );
		rLabel.OnFocusLost();
		rLabel.SetId( i );
		rLabel.SetTextShadow( TTRUE, 0xa0000000, 0.6f );
		rLabel.SetTextShadowOffset( 5.0f );
		m_oGridMenu.AddMenuGridItem( rLabel );

		if ( i < NUM_SELECTORS )
		{
			AToggleSlider& rSelector = m_aSelectors[ i ];
			rSelector.Create( "left_arrow", "left_arrow2", wszWidestValue );
			rSelector.SetText( GetValueText( i ) );
			rSelector.SetEnabled( TFALSE );
			rSelector.SetId( i );
			rSelector.SetCallbackUserData( this );
			rSelector.SetArrowFocusedCallback( fnArrowFocused );
			m_oGridMenu.AddMenuGridItem( rSelector );
		}
	}

	// Up and down move between the labels (the grid only follows these links), wrapping around
	for ( TINT i = 0; i < ROW_NUMOF; i++ )
		m_aLabels[ i ].SetSideElements( TNULL, TNULL, &m_aLabels[ ( i + ROW_NUMOF - 1 ) % ROW_NUMOF ], &m_aLabels[ ( i + 1 ) % ROW_NUMOF ] );

	m_oGridMenu.SetFocusAt( &m_aLabels[ 0 ] );
	m_iFocusedRow = 0;

	TFLOAT fMaxLabelWidth  = 0.0f;
	TFLOAT fMaxWidgetWidth = m_aSelectors[ 0 ].GetWidth();
	for ( TINT i = 0; i < ROW_NUMOF; i++ )
		fMaxLabelWidth = TMath::Max( fMaxLabelWidth, m_aLabels[ i ].GetWidth() );

	if ( fMaxLabelWidth <= fMaxWidgetWidth )
		m_oGridMenu.SetColumnWidth( 1, fMaxLabelWidth / fMaxWidgetWidth );
	else
		m_oGridMenu.SetColumnWidth( 1, fMaxWidgetWidth / fMaxLabelWidth );

	m_oGridMenu.ReflowChildren();

	for ( TINT i = 0; i < ROW_NUMOF; i++ )
	{
		m_aLabels[ i ].SetTransform( fMaxLabelWidth * 0.5f + m_aLabels[ i ].GetTransform().GetTranslation().x, m_aLabels[ i ].GetTransform().GetTranslation().y );
		m_aLabels[ i ].SetAttachment( T2GUIATTACHMENT_TOPLEFT, T2GUIATTACHMENT_TOPCENTER );
	}

	m_oDialog.AddChildTail( m_oGridMenu );
	m_oDialogTitle.SetText( GetText( TEXT_TITLE ) );
	m_bFocusedElementBloated = TFALSE;

	// In a game the world is loaded already: say when the render distance and the grass detail change
	m_bShowHint = AGameStateController::GetSingleton()->FindGameStateOnStack( TPS8D( "AFrontEndMainMenuState2" ) ) == TNULL;
	TFLOAT fHintHeight = 0.0f;

	if ( m_bShowHint )
	{
		T2GUIFont* pHintFont = T2GUIFontManager::FindFont( AGUI2STYLE_FONT_SECONDARY );
		m_oHint.Create( pHintFont, m_oGridMenu.GetWidth() );
		m_oHint.SetText( GetText( TEXT_HINT ) );
		m_oHint.SetColour( AGUI2STYLE_COLOR_SECONDARY );
		m_oHint.SetAttachment( T2GUIATTACHMENT_BOTTOMCENTER, T2GUIATTACHMENT_BOTTOMCENTER );
		m_oHint.SetTransform( 0.0f, -56.0f );
		m_oDialog.AddChildTail( m_oHint );
		fHintHeight = 40.0f;
	}

	AHudManager::GetSingleton()->FindElement<AMenuNavHudElement>()->SetTexts( 1050, 1051, -1 );

	BaseClass::OnInsertion();
	m_oDialog.SetDimensions( m_oGridMenu.GetWidth() + 128.0f, m_oGridMenu.GetHeight() + 150.0f + fHintHeight );
}

void AGraphicsOptionsState::OnRemoval()
{
	for ( TINT i = 0; i < NUM_SELECTORS; i++ )
		m_aSelectors[ i ].RemoveElements();

	for ( TINT i = 0; i < ROW_NUMOF; i++ )
		m_aLabels[ i ].RemoveSelf();

	if ( m_bShowHint )
		m_oHint.RemoveSelf();

	m_oGridMenu.RemoveSelf();

	AMenuNavHudElement::UpdateText();
	BaseClass::OnRemoval();
}

void AGraphicsOptionsState::OnActivate()
{
	BaseClass::OnActivate();
}

void AGraphicsOptionsState::OnMenuItemActivated( AGUI2MenuItem* a_pMenuItem )
{
	ASoundManager::GetSingleton()->PlayCue( soundbank::UI_MENUOK );
	ABYardMenuState::OnButtonActivated( TSTATICCAST( AGUI2Button, a_pMenuItem ) );
}

void AGraphicsOptionsState::OnMenuItemFocused( AGUI2MenuItem& a_rOldFocus, AGUI2MenuItem& a_rNewFocus )
{
}

void AGraphicsOptionsState::OnMenuClose()
{
	if ( m_bApply && !( m_oSettings == SwitchGraphics::Get() ) )
	{
		SwitchGraphics::Get() = m_oSettings;
		SwitchGraphics::Apply();
		SwitchGraphics::Save();
	}

	BaseClass::Remove();
}

#endif // TOSHI_SKU_SWITCH
