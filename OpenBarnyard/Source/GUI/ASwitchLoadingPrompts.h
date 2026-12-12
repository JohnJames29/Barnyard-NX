#pragma once

#ifdef TOSHI_SKU_SWITCH
#include "Assets/AMaterialLibrary.h"

namespace Toshi { class T2GUIRenderer; }

namespace ASwitchLoadingPrompts
{
	void ReplaceBakedPrompts( AMaterialLibrary::TTL& a_rLibrary );
	void Draw( const TCHAR* a_szPicture, Toshi::T2GUIRenderer* a_pRenderer );
}
#endif
