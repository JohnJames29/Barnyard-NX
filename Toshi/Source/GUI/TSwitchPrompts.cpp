#include "ToshiPCH.h"

#ifdef TOSHI_SKU_SWITCH
#include "TSwitchPrompts.h"
#include "T2GUI.h"
#include "T2GUIRenderer.h"
#include <Platform/GL/T2Texture_GL.h>
#include <Platform/Switch/TSwitch.h>
#include <Render/TRenderInterface.h>
#include <Render/TTextureFactory.h>
#include <Toshi/TUtil.h>

__asm__( ".section .rodata\n"
         ".balign 16\n"
         ".global g_aSwitchPromptAtlas\n"
         "g_aSwitchPromptAtlas:\n"
         ".incbin \"" BNX_PROMPT_ATLAS "\"\n"
         ".global g_aSwitchPromptAtlasEnd\n"
         "g_aSwitchPromptAtlasEnd:\n"
         ".previous\n" );

extern "C" const unsigned char g_aSwitchPromptAtlas[];
extern "C" const unsigned char g_aSwitchPromptAtlasEnd[];

TOSHI_NAMESPACE_START

namespace SwitchPrompts
{
	static T2Texture* s_pTexture;
	static TTexture* s_pTextureResource;
	static T2GUIMaterial* s_pMaterial;

	struct GlyphBounds
	{
		TINT left, top, right, bottom;
	};

	static GlyphBounds GetBounds( TWCHAR a_wcChar )
	{
		struct AtlasBounds
		{
			GlyphBounds bounds[ COUNT ];

			AtlasBounds()
			{
				for ( TINT i = 0; i < COUNT; ++i )
				{
					const TINT left = i % 8 * 64, top = i / 8 * 64;
					auto& ink = bounds[ i ];
					ink = { left + 63, top + 63, left, top };
					for ( TINT y = top; y < top + 64; ++y )
					{
						for ( TINT x = left; x < left + 64; ++x )
						{
							if ( g_aSwitchPromptAtlas[ 18 + ( y * 512 + x ) * 4 + 3 ] < 16 ) continue;
							ink.left   = TMath::Min( ink.left, x - 1 );
							ink.top    = TMath::Min( ink.top, y - 1 );
							ink.right  = TMath::Max( ink.right, x + 2 );
							ink.bottom = TMath::Max( ink.bottom, y + 2 );
						}
					}
				}
			}
		};
		static const AtlasBounds atlas;
		return atlas.bounds[ a_wcChar - FIRST ];
	}

	TFLOAT GetWidth( TWCHAR a_wcChar, TFLOAT a_fHeight )
	{
		const auto ink = GetBounds( a_wcChar );
		return a_fHeight * ( ink.right - ink.left ) / ( ink.bottom - ink.top );
	}

	TFLOAT GetHorizontalScale( TFLOAT a_fCanvasWidth, TFLOAT a_fCanvasHeight )
	{
		const auto* pDisplay = TRenderInterface::GetSingleton()->GetCurrentDisplayParams();
		return a_fCanvasWidth * pDisplay->uiHeight / ( a_fCanvasHeight * pDisplay->uiWidth );
	}

	void Draw( T2GUIRenderer* a_pRenderer, TWCHAR a_wcChar, TFLOAT a_fX, TFLOAT a_fY, TFLOAT a_fWidth, TFLOAT a_fHeight )
	{
		if ( !s_pTexture )
		{
			const TUINT uiSize = g_aSwitchPromptAtlasEnd - g_aSwitchPromptAtlas;
			void* pData = TMalloc( uiSize );
			TUtil::MemCopy( pData, g_aSwitchPromptAtlas, uiSize );
			s_pTexture = new T2Texture;
			s_pTexture->SetData( pData, uiSize );
			if ( s_pTexture->Load() )
			{
				auto* pFactory = TRenderInterface::GetSingleton()->GetSystemResource<TTextureFactory>( SYSRESOURCE_TEXTUREFACTORY );
				s_pTextureResource = pFactory->CreateFromT2Texture( s_pTexture );
				s_pMaterial = a_pRenderer->CreateMaterial( s_pTextureResource );
			}
			else
				Switch_LogDiagnostic( "error", "Could not load the Switch controller prompt atlas\n" );
		}

		if ( s_pMaterial )
		{
			const auto ink = GetBounds( a_wcChar );
			a_pRenderer->SetMaterial( s_pMaterial );
			a_pRenderer->RenderRectangle( { a_fX, a_fY }, { a_fX + a_fWidth, a_fY + a_fHeight },
			                              { ink.left / 512.0f, ink.top / 256.0f },
			                              { ink.right / 512.0f, ink.bottom / 256.0f } );
		}
	}

	void Destroy( T2GUIRenderer* a_pRenderer )
	{
		a_pRenderer->DestroyMaterial( s_pMaterial );
		s_pMaterial = TNULL;
		if ( s_pTextureResource )
			s_pTextureResource->DestroyResource();
		s_pTextureResource = TNULL;
		delete s_pTexture;
		s_pTexture = TNULL;
	}

	void Icon::Render()
	{
		if ( HasGlyph( m_wcGlyph ) )
		{
			auto* pRenderer = T2GUI::GetRenderer();
			if ( IsInFront() ) pRenderer->ResetZCoordinate();
			pRenderer->SetColour( GetColour() );
			const TFLOAT fHeight = GetHeight() * 0.80f; // Keep the pose slots clear when the icons pulse.
			const TFLOAT fWidth = SwitchPrompts::GetWidth( m_wcGlyph, fHeight );
			Draw( pRenderer, m_wcGlyph, -fWidth * 0.5f, -fHeight * 0.5f, fWidth, fHeight );
		}
		T2GUIElement::Render();
	}
}

TOSHI_NAMESPACE_END
#endif
