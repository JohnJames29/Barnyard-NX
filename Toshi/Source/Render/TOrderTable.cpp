#include "ToshiPCH.h"
#include "Render/TShader.h"
#include "Toshi/TPrefetch.h"
#include "Toshi/TSystem.h"
#include <algorithm>

//-----------------------------------------------------------------------------
// Enables memory debugging.
// Note: Should be the last include!
//-----------------------------------------------------------------------------
#include "Core/TMemoryDebugOn.h"

#ifdef TOSHI_SKU_SWITCH
#  include "Platform/Switch/TSwitch.h"
extern TBOOL g_bBnxTaskBench;

namespace
{
struct BnxFlushBench
{
	Toshi::TShader* pShader;
	TUINT64         uiTicks;
	TUINT32         uiPackets;
};

BnxFlushBench s_aBnxFlushBench[ 32 ];
TUINT32       s_uiBnxFlushPackets = 0;

// Memory census (bench=1): the cache lines that one frame's order-table flushes read through the packets (the packets
// themselves, their meshes, materials and skeleton instances), to see whether that working set fits the Cortex-A57's
// 32 KiB L1 data cache (512 lines) or its 2 MiB L2 (32768 lines). The [flushbench] report picks the next system frame;
// the census records every flush of it and is logged with the next report
enum BNXCENSUS
{
	BNXCENSUS_PACKET,
	BNXCENSUS_MESH,
	BNXCENSUS_MATERIAL,
	BNXCENSUS_SKELETON,
	BNXCENSUS_NUMOF
};

constexpr TUINT32 BNX_CENSUS_MAX = 8192;
TUINTPTR          s_aBnxCensus[ BNXCENSUS_NUMOF ][ BNX_CENSUS_MAX ];
TUINT32           s_auiBnxCensus[ BNXCENSUS_NUMOF ];
TUINT32           s_uiBnxCensusFrame    = ~0u;
TBOOL             s_bBnxCensusRecording = TFALSE;

void BnxCensusAdd( BNXCENSUS a_eKind, const void* a_pAddress, TUINT32 a_uiSize )
{
	if ( !a_pAddress ) return;

	for ( TUINTPTR uiLine = TUINTPTR( a_pAddress ) >> 6; uiLine <= ( TUINTPTR( a_pAddress ) + a_uiSize - 1 ) >> 6; uiLine++ )
	{
		if ( s_auiBnxCensus[ a_eKind ] < BNX_CENSUS_MAX )
			s_aBnxCensus[ a_eKind ][ s_auiBnxCensus[ a_eKind ]++ ] = uiLine;
	}
}

TUINT32 BnxCensusUnique( TUINTPTR* a_pLines, TUINT32 a_uiCount )
{
	std::sort( a_pLines, a_pLines + a_uiCount );
	return TUINT32( std::unique( a_pLines, a_pLines + a_uiCount ) - a_pLines );
}
} // namespace
#endif

// The run-time switch of the engine's software prefetches (Toshi/TPrefetch.h)
TBOOL g_bBnxPrefetch = TTRUE;

TOSHI_NAMESPACE_START

#ifdef TOSHI_SKU_SWITCH
void TOrderTable::LogBench( TUINT a_uiFrames )
{
	TCHAR szLine[ 1024 ];
	TINT  iLen = 0;

	for ( BnxFlushBench& rBench : s_aBnxFlushBench )
	{
		if ( !rBench.pShader ) break;
		if ( iLen < TINT( sizeof( szLine ) ) )
			iLen += snprintf( szLine + iLen, sizeof( szLine ) - iLen, "%s %.3f ms %u packets; ", rBench.pShader->GetClass()->GetName(),
			                  rBench.uiTicks * 625.0 / 12.0 / 1e6 / a_uiFrames, TUINT( rBench.uiPackets / a_uiFrames ) );
		rBench.uiTicks   = 0;
		rBench.uiPackets = 0;
	}

	if ( iLen ) Switch_LogDiagnostic( "flushbench", "a frame: %s\n", szLine );

	// The census of the frame recorded since the last report
	if ( s_auiBnxCensus[ BNXCENSUS_PACKET ] )
	{
		static TUINTPTR s_aAll[ BNXCENSUS_NUMOF * BNX_CENSUS_MAX ];
		TUINT32         auiUnique[ BNXCENSUS_NUMOF ];
		TUINT32         uiAll = 0;

		for ( TINT i = 0; i < BNXCENSUS_NUMOF; i++ )
		{
			auiUnique[ i ] = BnxCensusUnique( s_aBnxCensus[ i ], s_auiBnxCensus[ i ] );
			memcpy( s_aAll + uiAll, s_aBnxCensus[ i ], auiUnique[ i ] * sizeof( TUINTPTR ) );
			uiAll += auiUnique[ i ];
		}

		const TUINT32 uiUnique = BnxCensusUnique( s_aAll, uiAll );
		Switch_LogDiagnostic( "memcensus", "one frame's flushes read %u distinct 64-byte lines (%u KiB) through the packets: packets %u, meshes %u, "
		                                   "materials %u, skeleton instances %u; L1 holds 512, L2 32768%s\n",
		                      uiUnique, uiUnique * 64 / 1024, auiUnique[ BNXCENSUS_PACKET ], auiUnique[ BNXCENSUS_MESH ], auiUnique[ BNXCENSUS_MATERIAL ],
		                      auiUnique[ BNXCENSUS_SKELETON ], s_auiBnxCensus[ BNXCENSUS_PACKET ] >= BNX_CENSUS_MAX ? " (capped)" : "" );
	}

	memset( s_auiBnxCensus, 0, sizeof( s_auiBnxCensus ) );
	s_uiBnxCensusFrame = g_oSystemManager.GetFrameCount() + 1;
}
#endif

// $Barnyard: FUNCTION 006d5a60
void TOrderTable::CreateStaticData( TUINT a_uiMaxMaterials, TUINT a_uiMaxRenderPackets )
{
	s_uiMaxRenderPackets = a_uiMaxRenderPackets;
	s_uiNumRenderPackets = 0;

	s_pRenderPackets         = new TRenderPacket[ a_uiMaxRenderPackets ];
	s_uiOrigMaxRenderPackets = a_uiMaxRenderPackets;

	s_pRegMaterials  = new TRegMaterial[ a_uiMaxMaterials ];
	s_uiMaxMaterials = a_uiMaxMaterials;

	for ( TSIZE i = 0; i < s_uiMaxMaterials; i++ )
	{
		s_pRegMaterials[ i ].SetOrderTable( TNULL );
		s_llRegMatFreeList.InsertTail( &s_pRegMaterials[ i ] );
	}
}

TRenderPacket* TOrderTable::AllocRenderPacket()
{
	TASSERT( s_uiNumRenderPackets + 1 < s_uiMaxRenderPackets );
	TRenderPacket* packet = &s_pRenderPackets[ s_uiNumRenderPackets++ ];
	return s_uiNumRenderPackets < s_uiMaxRenderPackets ? &s_pRenderPackets[ s_uiNumRenderPackets ] : TNULL;
}

// $Barnyard: FUNCTION 006c4610
TOrderTable::TOrderTable()
{
	m_pLastRegMat = TNULL;
	m_pShader     = TNULL;
}

// $Barnyard: FUNCTION 006d5d60
TOrderTable::~TOrderTable()
{
	DestroyStaticData();
}

// $Barnyard: FUNCTION 006d5910
void TOrderTable::Render()
{
	TPROFILER_SCOPE();

	for ( auto it = m_pLastRegMat; it != TNULL; it = it->GetNextRegMat() )
	{
		it->Render();
	}

	s_uiNumRenderPackets = 0;
	m_pLastRegMat        = TNULL;
}

#ifdef TOSHI_SKU_SWITCH
// Barnyard-NX benchmark: the GPU mark name of an order table, "<shader> <priority>" (the passes of [gpupass] are told
// apart by the name's address, so each table keeps its own string)
static const TCHAR* BnxOrderTableMarkName( const TOrderTable* a_pTable, TINT a_iPriority, const TCHAR* a_szShader )
{
	struct Entry
	{
		const TOrderTable* pTable;
		TCHAR              szName[ 48 ];
	};
	static Entry s_aEntries[ 64 ];

	for ( Entry& rEntry : s_aEntries )
	{
		if ( rEntry.pTable == a_pTable ) return rEntry.szName;

		if ( !rEntry.pTable )
		{
			rEntry.pTable = a_pTable;
			snprintf( rEntry.szName, sizeof( rEntry.szName ), "%s%+d", a_szShader, a_iPriority );
			return rEntry.szName;
		}
	}

	return a_szShader;
}
#endif

// $Barnyard: FUNCTION 006d5970
void TOrderTable::Flush()
{
	TPROFILER_SCOPE();

	if ( s_uiMaxNumRenderPackets < s_uiNumRenderPackets )
	{
		s_uiMaxNumRenderPackets = s_uiNumRenderPackets;
	}

#ifdef TOSHI_SKU_SWITCH
	const TUINT64 uiBnxStart = g_bBnxTaskBench ? Switch_GetTick() : 0;
	s_uiBnxFlushPackets      = 0;
#endif

#ifdef TOSHI_SKU_SWITCH
	s_bBnxCensusRecording = uiBnxStart && g_oSystemManager.GetFrameCount() == s_uiBnxCensusFrame;
	const TBOOL bBnxDraws = m_pLastRegMat != TNULL;
#endif

	m_pShader->StartFlush();

	for ( auto it = m_pLastRegMat; it != TNULL; it = it->GetNextRegMat() )
	{
		// The next material's PreRender reads it
		if ( it->GetNextRegMat() )
			BNX_PREFETCH( it->GetNextRegMat()->GetMaterial() );

		it->Render();
	}

	m_pShader->EndFlush();

#ifdef TOSHI_SKU_SWITCH
	if ( uiBnxStart )
	{
		if ( bBnxDraws ) Switch_GpuMark( BnxOrderTableMarkName( this, GetPriority(), m_pShader->GetClass()->GetName() ) );

		for ( BnxFlushBench& rBench : s_aBnxFlushBench )
		{
			if ( rBench.pShader != m_pShader && rBench.pShader ) continue;
			rBench.pShader = m_pShader;
			rBench.uiTicks += Switch_GetTick() - uiBnxStart;
			rBench.uiPackets += s_uiBnxFlushPackets;
			break;
		}
	}
#endif

	s_uiNumRenderPackets = 0;
	m_pLastRegMat        = TNULL;
}

// $Barnyard: FUNCTION 006d5be0
TRegMaterial* TOrderTable::RegisterMaterial( TMaterial* pMat )
{
	TASSERT( s_uiNumRenderPackets == 0 );

	TRegMaterial* pCurrentRegMat = pMat->GetRegMaterial();
	if ( pCurrentRegMat != TNULL )
		return pCurrentRegMat;

	TASSERT( TFALSE == s_llRegMatFreeList.IsEmpty() );

	if ( s_llRegMatFreeList.IsEmpty() )
		return TNULL;

	TRegMaterial* pRegMat = s_llRegMatFreeList.RemoveHead();
	s_llRegMatRegisteredList.InsertTail( pRegMat );
	s_uiNumRegisteredMaterials += 1;

	pRegMat->SetFlags( TRegMaterial::State_Registered );
	pRegMat->SetMaterial( pMat );
	pRegMat->SetOrderTable( this );
	pMat->SetRegMaterial( pRegMat );

	return pRegMat;
}

// $Barnyard: FUNCTION 006d5c60
void TOrderTable::DeregisterMaterial( TRegMaterial* pRegMat )
{
	if ( HASANYFLAG( pRegMat->GetFlags(), TRegMaterial::State_Registered ) )
	{
		TASSERT( s_uiNumRenderPackets == 0 );

		TMaterial* pMaterial = pRegMat->GetMaterial();

		pRegMat->Remove();
		s_llRegMatFreeList.InsertHead( pRegMat );
		s_uiNumRegisteredMaterials -= 1;

		pRegMat->SetFlags( 0 );
		pRegMat->SetMaterial( TNULL );
		pRegMat->SetOrderTable( TNULL );
		pMaterial->SetRegMaterial( TNULL );
	}
}

// $Barnyard: FUNCTION 006d5cd0
void TOrderTable::DeregisterAllMaterials()
{
	while ( !s_llRegMatRegisteredList.IsEmpty() )
	{
		DeregisterMaterial( s_llRegMatRegisteredList.Head() );
	}
}

void TOrderTable::UseMaterial( TRegMaterial* a_pRegMat )
{
	if ( !HASANYFLAG( a_pRegMat->GetFlags(), TRegMaterial::State_Used ) )
	{
		a_pRegMat->SetFlags( a_pRegMat->GetFlags() | TRegMaterial::State_Used );
		a_pRegMat->SetNextRegMat( m_pLastRegMat );
		m_pLastRegMat = a_pRegMat;
	}
}

void TOrderTable::DestroyStaticData()
{
	if ( s_pRegMaterials )
	{
		DeregisterAllMaterials();
		s_llRegMatFreeList.RemoveAll();

		delete[] s_pRegMaterials;
		s_pRegMaterials = TNULL;
	}

	delete[] s_pRenderPackets;
	s_pRenderPackets = TNULL;
}

void TRegMaterial::Render()
{
	TPROFILER_SCOPE();

	m_pMaterial->PreRender();

	for ( auto pPacket = m_pLastRenderPacket; pPacket != TNULL; pPacket = pPacket->GetNextPacket() )
	{
#ifdef TOSHI_SKU_SWITCH
		s_uiBnxFlushPackets++;

		if ( s_bBnxCensusRecording )
		{
			BnxCensusAdd( BNXCENSUS_PACKET, pPacket, sizeof( TRenderPacket ) );
			BnxCensusAdd( BNXCENSUS_MESH, pPacket->GetMesh(), 128 );
			BnxCensusAdd( BNXCENSUS_MATERIAL, pPacket->GetMaterial(), 64 );
			BnxCensusAdd( BNXCENSUS_SKELETON, pPacket->GetSkeletonInstance(), 64 );
		}
#endif

		// Two packets ahead: the mesh and skeleton instance the shader reads first. The pointers are read from live
		// packets of this list; only the objects they point to are asked for
		if ( TRenderPacket* pAhead = pPacket->GetNextPacket() )
		{
			if ( ( pAhead = pAhead->GetNextPacket() ) )
			{
				BNX_PREFETCH( pAhead->GetMesh() );
				if ( pAhead->GetSkeletonInstance() ) BNX_PREFETCH( pAhead->GetSkeletonInstance() );
			}
		}

		pPacket->GetMesh()->GetOwnerShader()->Render( pPacket );
	}

	m_pLastRenderPacket = TNULL;
	SetFlags( m_State & ~State_Used );
	m_pMaterial->PostRender();
}

// $Barnyard: FUNCTION 006d59f0
TRenderPacket* TRegMaterial::AddRenderPacket( TMesh* pMesh )
{
	TRenderPacket* pPreviousPacket = m_pLastRenderPacket;

	m_pLastRenderPacket = TOrderTable::AllocRenderPacket();
	m_pLastRenderPacket->SetNextPacket( pPreviousPacket );

	m_pOrderTable->UseMaterial( this );
	m_pLastRenderPacket->SetMesh( pMesh );
	m_pLastRenderPacket->SetMaterial( pMesh->GetMaterial() );

	return m_pLastRenderPacket;
}

TOSHI_NAMESPACE_END
