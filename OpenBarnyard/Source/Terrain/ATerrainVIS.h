#pragma once
#include "ATerrainSection.h"
#include "ATerrainLocator.h"
#include "ATerrainLODBlock.h"
#include "Assets/AMaterialLibrary.h"
#include <Render/TAnimation.h>

struct ATerrainOrderDVIS
{
	struct Info
	{
		TUINT16         uiGroupIndex;
		ATerrainLODType eLODType;
	};

	TINT  iCount;
	TPtr32<Info> pInfo;
};

class ATerrainVIS
{
public:
	friend class ATerrainInterface;
	friend class ATerrainSection;

public:
	void LoadSkeleton();
	void Destroy();

	ATerrainLocatorList* GetLocatorList() const { return m_pLocatorList; }
	TINT32               GetNumSections() const { return m_iNumSections; }
	ATerrainSection*     GetSections() const { return m_pSections; }
	ATerrainLODBlock*    GetPersistantBlock() const { return m_pPersistantTerrainBlock; }

private:
	TPtr32<const TCHAR> m_szKeyLibrary;
	TPtr32<const TCHAR> m_szMatLibrary;
	TPtr32<const TCHAR> m_szSkelFilePath;
	TPtr32<Toshi::TKeyframeLibrary> m_pKeyframeLibrary;
	TPtr32<AMaterialLibrary> m_pMaterialLibrary;
	TPtr32<Toshi::TTRB> m_pMaterialLibraryTRB;
	TPtr32<ATerrainLocatorList> m_pLocatorList;
	TINT32                   m_iNumSections;
	TPtr32<ATerrainSection> m_pSections;
	TUINT32                  m_uiHighBlockSize;
	TINT32                   m_iNumHighBlocks;
	TPtr32<TPtr32<ATerrainLODBlock>> m_ppHighBlocks;
	TUINT32                  m_uiLowBlockSize;
	TINT32                   m_iNumLowBlocks;
	TPtr32<TPtr32<ATerrainLODBlock>> m_ppLowBlocks;
	TUINT32                  m_uiPersistantTerrainBlockSize;
	TPtr32<ATerrainLODBlock> m_pPersistantTerrainBlock;
};
