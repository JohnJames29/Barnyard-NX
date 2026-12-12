#pragma once

#ifdef TOSHI_SKU_SWITCH
#include <Input/TInputDeviceController.h>
#include "T2GUIRectangle.h"

TOSHI_NAMESPACE_START

class T2GUIRenderer;

namespace SwitchPrompts
{
	constexpr TWCHAR FIRST = L'\uE000';
	constexpr TINT COUNT = TInputDeviceController::VIRTSTK_DPAD - TInputDeviceController::BUTTON_DPAD_UP + 1;

	inline bool HasGlyph( TWCHAR a_wcChar ) { return a_wcChar >= FIRST && a_wcChar < FIRST + COUNT; }
	inline bool HasDoodad( TInputDevice::Doodad a_iDoodad )
	{
		return a_iDoodad >= TInputDeviceController::BUTTON_DPAD_UP && a_iDoodad <= TInputDeviceController::VIRTSTK_DPAD;
	}
	inline TWCHAR Glyph( TInputDevice::Doodad a_iDoodad )
	{
		return FIRST + ( a_iDoodad - TInputDeviceController::BUTTON_DPAD_UP );
	}

	TFLOAT GetWidth( TWCHAR a_wcChar, TFLOAT a_fHeight );
	TFLOAT GetHorizontalScale( TFLOAT a_fCanvasWidth, TFLOAT a_fCanvasHeight );
	void Draw( T2GUIRenderer* a_pRenderer, TWCHAR a_wcChar, TFLOAT a_fX, TFLOAT a_fY, TFLOAT a_fWidth, TFLOAT a_fHeight );
	void Destroy( T2GUIRenderer* a_pRenderer );

	class Icon : public T2GUIRectangle
	{
	public:
		void SetDoodad( TInputDevice::Doodad a_iDoodad ) { m_wcGlyph = Glyph( a_iDoodad ); }
		void Render() override;

	private:
		TWCHAR m_wcGlyph = 0;
	};
}

TOSHI_NAMESPACE_END
#endif
