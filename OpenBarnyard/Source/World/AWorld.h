#pragma once
#include <Render/TMesh.h>
#include <Math/TVector2.h>
#include <Math/TVector3.h>
#include <Math/TPlane.h>
#include <Math/TSphere.h>
#include <Math/TMatrix44.h>

struct CullBox
{
	TFLOAT x;
	TFLOAT y;
	TFLOAT width;
	TFLOAT height;
};

struct CellSettings
{
	TPtr32<CellSettings> pNext;
	CullBox       oCullBox;
	TINT          Unknown;
};

struct CellNode
{
	TINT          iCellIndex;
	TPtr32<CellSettings> pCellSettings;
	TINT          Unknown;
};

struct FrustumPlane
{
	Toshi::TPlane oPlane;
	TUINT         uiClipFlag;
};

enum FrustumIntersectSphereResult
{
	FISR_ALL_VISIBLE,
	FISR_NOT_VISIBLE,
	FISR_PARTIALLY_VISIBLE,
};

class Frustum
{
public:
	Frustum();

	void                         InitReduce();
	FrustumIntersectSphereResult IntersectSphereReduce( const Toshi::TSphere& a_rSphere );

	void Transform( const Frustum& a_rFrustum, const Toshi::TMatrix44& a_rMatrix );

public:
	TUINT16        aUnknown[ 6 ];
	FrustumPlane   aFrustumPlanes[ 6 ];
	Toshi::TPlane* apActivePlanes[ 6 ];
	TINT           iActivePlaneCount;
};

struct WorldVertex
{
	Toshi::TVector3 Position;
#ifndef E3_2006_COMPATIBILITY
	Toshi::TVector3 Normal;
#endif
	Toshi::TVector3 Color;
	Toshi::TVector2 UV;
};

struct CellMesh
{
	TPtr32<Toshi::TMesh> pMesh;
	TUINT32       uiNumIndices;
	TUINT32       uiNumVertices1;
	TUINT16       uiNumVertices2;
	TPtr32<TCHAR> szMaterialName;
	TPtr32<WorldVertex> pVertices;
	TPtr32<TUINT16> pIndices;
};

struct CellMeshSphere
{
	Toshi::TSphere m_BoundingSphere;
	TPtr32<CellMesh> m_pCellMesh;
};

struct CellSphereTreeLeafNode
{
	TUINT32 m_uiNumMeshes;

	TUINT16& GetMeshIndex( TUINT32 a_uiIndex )
	{
		TASSERT( a_uiIndex < m_uiNumMeshes );
		return *( (TUINT16*)( this + 1 ) + a_uiIndex );
	}

	struct CellSphereTreeBranchNode* End()
	{
		// Barnyard-NX: the tree is 32-bit TRB data, aligned to 4 bytes. TAlignPointerUp's default is the size of a
		// pointer, 8 on ARM64, which puts the next node 4 bytes off after some leaves: the walk of a fully visible
		// subtree then read garbage and stopped early, so the cells after it were not drawn (camera dependent holes
		// in the terrain)
		return (struct CellSphereTreeBranchNode*)TAlignPointerUp( ( (TUINT16*)( this + 1 ) ) + m_uiNumMeshes, 4 );
	}
};

struct CellSphereTreeBranchNode
{
	Toshi::TSphere            m_BoundingSphere;
	TPtr32<CellSphereTreeBranchNode> m_pRight;

	TBOOL IsLeaf() const { return m_pRight == TNULL; }

	CellSphereTreeLeafNode* GetLeafNode()
	{
		TASSERT( IsLeaf() );
		return (CellSphereTreeLeafNode*)( this + 1 );
	}

	CellSphereTreeBranchNode* GetSubNode()
	{
		TASSERT( !IsLeaf() );
		return (CellSphereTreeBranchNode*)( this + 1 );
	}

	CellSphereTreeBranchNode* GetPrevNode()
	{
		return (CellSphereTreeBranchNode*)( this - 1 );
	}
};

struct Cell
{
	using FLAGS = TUINT;
	enum FLAGS_ : FLAGS
	{
		FLAGS_BUILDING = BITFLAG( 0 )
	};

	FLAGS                     uiFlags;
	TCHAR                     UNKNOWNDATA1[ 108 ];
	TINT                      m_iSomeCount;
	TCHAR                     UNKNOWNDATA2[ 12 ];
	TPtr32<CellNode> pNode;
	TUINT32                   uiNumMeshes;
	TPtr32<TPtr32<CellMeshSphere>> ppCellMeshSpheres;
	TPtr32<CellSphereTreeBranchNode> pTreeBranchNodes;
};

struct World
{
	TINT32 m_iNumCells;
	TPtr32<TPtr32<Cell>> m_ppCells;
};

struct WorldDatabase
{
	TUINT32 m_uiNumWorlds;
	TPtr32<TPtr32<World>> m_ppWorlds;
};

struct RenderData
{
	Cell*    pCell;
	Frustum* pFrustum;
};
