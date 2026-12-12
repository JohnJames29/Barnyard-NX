#pragma once
#ifdef TOSHI_SKU_SWITCH
#  include "ABYardMenuState.h"
#  include "AControlOptionsState.h"
#  include "Platform/Switch/ASwitchGraphics.h"

// Barnyard-NX: Options > Graphics, rows of a label and a ◀ value ▶ selector like the control options.
// A applies the changes and closes, B closes without them; A on Restore Defaults sets the original values.
class AGraphicsOptionsState : public ABYardMenuState
{
public:
	TDECLARE_CLASS( AGraphicsOptionsState, ABYardMenuState );

	enum ROW
	{
		ROW_PRESET,
		ROW_FRAMERATE,
		ROW_FPSCOUNTER,
		ROW_RENDERDISTANCE,
		ROW_GRASS,
		ROW_RESOLUTION,
		ROW_ANISOTROPY,
		ROW_MSAA,
		ROW_RESTOREDEFAULTS,
		ROW_NUMOF
	};

	static constexpr TINT NUM_SELECTORS = ROW_RESTOREDEFAULTS;

	// The title in the current language, for the options menu
	static const TWCHAR* GetTitle();

public:
	AGraphicsOptionsState();
	~AGraphicsOptionsState();

	virtual TBOOL ProcessInput( const Toshi::TInputInterface::InputEvent* a_pInputEvent ) OVERRIDE;
	virtual TBOOL ProcessCommand( AInputCommand a_eInputCommand, const Toshi::TInputInterface::InputEvent* a_pInputEvent, TBOOL& a_rStopEvents ) OVERRIDE;
	virtual TBOOL OnUpdate( TFLOAT a_fDeltaTime ) OVERRIDE;
	virtual void  OnInsertion() OVERRIDE;
	virtual void  OnRemoval() OVERRIDE;
	virtual void  OnActivate() OVERRIDE;
	virtual void  OnMenuItemActivated( AGUI2MenuItem* a_pMenuItem ) OVERRIDE;
	virtual void  OnMenuItemFocused( AGUI2MenuItem& a_rOldFocus, AGUI2MenuItem& a_rNewFocus ) OVERRIDE;
	virtual void  OnMenuClose() OVERRIDE;

private:
	void          Step( TINT a_iRow, TINT a_iDirection );
	const TWCHAR* GetValueText( TINT a_iRow );
	void          UpdateValueTexts();
	void          UpdateLabelScale( AGUI2MenuGridTextItem& a_rLabel, TFLOAT a_fDeltaTime );

private:
	AGUI2MenuGrid             m_oGridMenu;
	AGUI2MenuGridTextItem     m_aLabels[ ROW_NUMOF ];
	AToggleSlider             m_aSelectors[ NUM_SELECTORS ];
	AGUI2TextBox              m_oHint;
	TBOOL                     m_bShowHint = TFALSE;
	TINT                      m_iFocusedRow = 0;
	TBOOL                     m_bApply      = TFALSE;
	SwitchGraphics::Settings  m_oSettings;
	TFLOAT                    m_fLabelScale = 1.0f;
	TWCHAR                    m_aValueTexts[ NUM_SELECTORS ][ 32 ];
};

#endif // TOSHI_SKU_SWITCH
