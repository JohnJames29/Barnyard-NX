#include "pch.h"
#include "GUI/ASwitchLoadingPrompts.h"
#include "AMaterialLibrary.h"
#include "AMaterialLibraryManager.h"

#include <Render/TRenderInterface.h>

//-----------------------------------------------------------------------------
// Enables memory debugging.
// Note: Should be the last include!
//-----------------------------------------------------------------------------
#include <Core/TMemoryDebugOn.h>

TOSHI_NAMESPACE_USING

// $Barnyard: FUNCTION 00615cc0
AMaterialLibrary::AMaterialLibrary()
{
	m_iNumTextures = 0;
}

// $Barnyard: FUNCTION 00615d20
TBOOL AMaterialLibrary::LoadTTLData( void* a_pTTLData )
{
	TPROFILER_SCOPE();

#ifdef BARNYARD_COMMUNITY_PATCH

	TANONYMOUSVAR( TRenderInterface::MemBlockScope );

#endif // BARNYARD_COMMUNITY_PATCH

	TTL* pTTL = TSTATICCAST( TTL, a_pTTLData );

#ifdef TOSHI_SKU_SWITCH
	ASwitchLoadingPrompts::ReplaceBakedPrompts( *pTTL );
#endif

	auto pLibList     = AMaterialLibraryManager::List::GetSingleton();
	TINT iNumTextures = 0;

	if ( ms_bSkipLoadedTextures )
	{
		for ( TINT i = 0; i < pTTL->iNumTextures; i++ )
		{
			if ( !pLibList->FindTexture( pTTL->pTextureInfos[ i ].szFileName, TNULL, TNULL ) )
			{
				iNumTextures++;
			}
		}
	}
	else
	{
		iNumTextures = pTTL->iNumTextures;
	}

	m_pTexturesArray = new ATexture[ iNumTextures ];
	m_pTextures      = m_pTexturesArray;
	m_iNumTextures   = iNumTextures;

	for ( TINT i = 0; i < iNumTextures; i++ )
	{
		auto pTexInfo = &pTTL->pTextureInfos[ i ];

		if ( !ms_bSkipLoadedTextures || !pLibList->FindTexture( pTexInfo->szFileName, TNULL, TNULL ) )
		{
			TASSERT( pTexInfo->eFormat == TTEX_FMT_WIN_DDS, "No support of other texture types" );
			m_pTextures[ i ].Name = pTexInfo->szFileName;

			if ( pTexInfo->eFormat == TTEX_FMT_WIN_DDS )
			{
				auto pTexture = new Toshi::T2Texture;

				if ( pTexture )
				{
					TUINT uiDataSize = pTexInfo->uiDataSize;
					void* pDataSrc   = pTexInfo->pData;

#ifdef BARNYARD_COMMUNITY_PATCH
					TFile* pTextureOverrideFile = TNULL;

					if ( ms_iTextureOverrides )
					{
						TString8 strOverridePath = "Data\\Textures\\";
						strOverridePath += pTexInfo->szFileName;
						FixPathSlashes( strOverridePath );

						pTextureOverrideFile = TFile::Create( strOverridePath, TFILEMODE_READ );

#ifdef TOSHI_SKU_SWITCH
						// Barnyard-NX: the Switch button glyphs live in Data\Textures\Misc; button textures of other
						// libraries (MechMan's ps2_*_big_lit...) are looked up there too, whatever their own folder
						if ( !pTextureOverrideFile )
						{
							const TCHAR* szBaseName = pTexInfo->szFileName;

							for ( const TCHAR* p = szBaseName; *p; p++ )
								if ( *p == '\\' || *p == '/' ) szBaseName = p + 1;

							if ( !T2String8::CompareNoCase( szBaseName, "gc_", 3 ) || !T2String8::CompareNoCase( szBaseName, "ps2_", 4 ) ||
							     !T2String8::CompareNoCase( szBaseName, "PC_Arrow_Keys.", 14 ) )
							{
								TString8 strGlyphPath = "Data\\Textures\\Misc\\";
								strGlyphPath += szBaseName;
								FixPathSlashes( strGlyphPath );
								pTextureOverrideFile = TFile::Create( strGlyphPath, TFILEMODE_READ );
							}
						}
#endif // TOSHI_SKU_SWITCH

						if ( pTextureOverrideFile )
						{
							uiDataSize = pTextureOverrideFile->GetSize();
						}
					}
#endif // BARNYARD_COMMUNITY_PATCH
					
					void* pData = TMalloc( uiDataSize );

#ifdef BARNYARD_COMMUNITY_PATCH
					if ( pTextureOverrideFile )
						pTextureOverrideFile->Read( pData, uiDataSize );
					else
#endif // BARNYARD_COMMUNITY_PATCH
					Toshi::TUtil::MemCopy( pData, pDataSrc, uiDataSize );

					pTexture->SetData( pData, uiDataSize );
					pTexture->Load();
				}

				m_pTextures[ i ].pTexture = pTexture;
			}
		}
	}

	return TTRUE;
}

// $Barnyard: FUNCTION 00616000
TBOOL AMaterialLibrary::LoadTTLFile( const TCHAR* a_szFilePath )
{
	if ( m_TRB.Load( a_szFilePath ) != TTRB::ERROR_OK ) return TFALSE;
	auto* pTTL = m_TRB.GetSymbolAddress( "TTL" );
	const TBOOL bLoaded = pTTL && LoadTTLData( pTTL );
	m_TRB.Close();

	return bLoaded;
}

// $Barnyard: FUNCTION 00616040
TBOOL AMaterialLibrary::LoadTRBFile( Toshi::TTRB* a_pTRB )
{
	void* pTTL = a_pTRB->GetSymbolAddress( "TTL" );
	TASSERT( TNULL != pTTL );

	LoadTTLData( pTTL );
	a_pTRB->Close();

	return TTRUE;
}

void AMaterialLibrary::Destroy()
{
	Node::Remove();
	DestroyTextures();
	delete this;
}

// $Barnyard: FUNCTION 00615f60
void AMaterialLibrary::DestroyTextures()
{
	for ( TINT i = 0; i < m_iNumTextures; i++ )
	{
		if ( m_pTextures[ i ].pTexture )
		{
			delete m_pTextures[ i ].pTexture;
			m_pTextures[ i ].pTexture = TNULL;
		}
	}

	m_pTextures    = TNULL;
	m_iNumTextures = 0;
	delete[] m_pTexturesArray;
	m_pTexturesArray = TNULL;
}

// $Barnyard: FUNCTION 00615f10
TINT AMaterialLibrary::FindTextureIndex( const TCHAR* a_szTextureName )
{
	for ( TINT i = 0; i < m_iNumTextures; i++ )
	{
		if ( Toshi::TStringManager::String8CompareNoCase( m_pTextures[ i ].Name, a_szTextureName ) == 0 )
		{
			return i;
		}
	}

	return -1;
}
