// Barnyard-NX: Switch controllers. The shared TInputWASMDeviceController reads a PadState that the web page
// fills; here libnx's pad API fills it every frame (handheld, Joy-Con pairs, Pro Controller: any of them).
//
// Bits are doodad - BUTTON_DPAD_UP. CONTEXT_1..4 are the face buttons by their Xbox position (Y, B, A, X).
// Nintendo's labels are used, not the positions: A (right) confirms like Xbox A, B (bottom) goes back like Xbox B.
#include "ToshiPCH.h"
#include "Platform/WASM/Input/TInputDeviceController_WASM.h"
#include "Platform/Switch/TSwitch.h"

#include <switch.h>

extern "C" void* WASM_GetPadState();

TOSHI_NAMESPACE_USING

enum PadBit : TUINT32
{
	BIT_DPAD_UP     = 0,
	BIT_DPAD_RIGHT  = 1,
	BIT_DPAD_DOWN   = 2,
	BIT_DPAD_LEFT   = 3,
	BIT_SELECT      = 4,
	BIT_START       = 5,
	BIT_STICK_LEFT  = 6,
	BIT_STICK_RIGHT = 7,
	BIT_XBOX_Y      = 8,
	BIT_XBOX_B      = 9,
	BIT_XBOX_A      = 10,
	BIT_XBOX_X      = 11,
	BIT_LB          = 12,
	BIT_LT          = 13,
	BIT_RB          = 14,
	BIT_RT          = 15,
};

static PadState s_oPad;
static TBOOL    s_bPadInitialised;

static const struct
{
	u64     uiNx;
	TUINT32 uiBit;
} s_aButtons[] = {
	{ HidNpadButton_Up, BIT_DPAD_UP },
	{ HidNpadButton_Right, BIT_DPAD_RIGHT },
	{ HidNpadButton_Down, BIT_DPAD_DOWN },
	{ HidNpadButton_Left, BIT_DPAD_LEFT },
	{ HidNpadButton_Minus, BIT_SELECT },
	{ HidNpadButton_Plus, BIT_START },
	{ HidNpadButton_StickL, BIT_STICK_LEFT },
	{ HidNpadButton_StickR, BIT_STICK_RIGHT },
	// Mapped by label, so the A/B/X/Y glyphs of the original prompts name the Switch button to press
	{ HidNpadButton_A, BIT_XBOX_A },
	{ HidNpadButton_B, BIT_XBOX_B },
	{ HidNpadButton_X, BIT_XBOX_X },
	{ HidNpadButton_Y, BIT_XBOX_Y },
	{ HidNpadButton_L, BIT_LB },
	{ HidNpadButton_ZL, BIT_LT },
	{ HidNpadButton_R, BIT_RB },
	{ HidNpadButton_ZR, BIT_RT },
};

static TFLOAT StickAxis( s32 a_iValue )
{
	TFLOAT fValue = TFLOAT( a_iValue ) / TFLOAT( JOYSTICK_MAX );
	return fValue > 1.0f ? 1.0f : ( fValue < -1.0f ? -1.0f : fValue );
}

void Switch_UpdatePads()
{
	if ( !s_bPadInitialised )
	{
		// Player 1 can use any controller: handheld, both Joy-Con or a Pro Controller
		padConfigureInput( 1, HidNpadStyleSet_NpadStandard );
		padInitializeDefault( &s_oPad );
		s_bPadInitialised = TTRUE;
	}

	padUpdate( &s_oPad );
	Switch_PadsPolled();

	const u64 uiHeld   = padGetButtons( &s_oPad );
	auto      pState   = TSTATICCAST( TInputWASMDeviceController::PadState, WASM_GetPadState() );
	TUINT32   uiButtons = 0;

	for ( const auto& rButton : s_aButtons )
	{
		if ( uiHeld & rButton.uiNx )
			uiButtons |= 1u << rButton.uiBit;
	}

	const HidAnalogStickState oLeft  = padGetStickPos( &s_oPad, 0 );
	const HidAnalogStickState oRight = padGetStickPos( &s_oPad, 1 );

	pState->uiButtons    = uiButtons;
	pState->afSticks[ 0 ] = StickAxis( oLeft.x );
	pState->afSticks[ 1 ] = -StickAxis( oLeft.y ); // Y is down
	pState->afSticks[ 2 ] = StickAxis( oRight.x );
	pState->afSticks[ 3 ] = -StickAxis( oRight.y );
	pState->uiFlags      = TInputWASMDeviceController::PADFLAGS_NOMOUSE;
}
