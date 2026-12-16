#pragma once
#include "Render/AGrassShader/AGrassShader.h"

#include <Render/TOrderTable.h>

#include "Platform/GL/TGLHeaders.h"
#include <Platform/GL/TRenderInterface_GL.h>
#include <Platform/GL/TVertexBlockResource_GL.h>
#include <Platform/GL/TIndexBlockResource_GL.h>
#include <Platform/GL/TIndexPoolResource_GL.h>

namespace Toshi
{
class TTextureResourceHAL;
}

extern MODAPI Toshi::TTextureResourceHAL* g_pGrassShaderTerrainTexture;

class MODAPI AGrassShaderHAL
    : public AGrassShader
{
public:
	TDECLARE_CLASS( AGrassShaderHAL, AGrassShader );

	enum CONSTANT_ : TINT
	{
		CONSTANT_MVP        = 0,
		CONSTANT_AMBIENT    = 4,
		CONSTANT_SHADOW     = 5,
		CONSTANT_ONE        = 6,
		CONSTANT_LAYER      = 7,
		CONSTANT_ANIMATION  = 8,
		CONSTANT_ALPHATEST  = 9,
		CONSTANT_FOG        = 10,
		CONSTANT_FOGCOLOUR  = 11,
		CONSTANT_STAGES     = 12,
		CONSTANT_LAYERS     = 13, // instanced: 2 per layer (offset; UV scale, texture stage on)
	};

	// The base and up to 5 shell layers of a grass mesh, drawn as instances of one draw
	static constexpr TINT MAX_LAYERS = 5;

public:
	AGrassShaderHAL();
	~AGrassShaderHAL();

	//-----------------------------------------------------------------------------
	// Toshi::TShader
	//-----------------------------------------------------------------------------
	virtual void  Flush() OVERRIDE;
	virtual void  StartFlush() OVERRIDE;
	virtual void  EndFlush() OVERRIDE;
	virtual TBOOL Create() OVERRIDE;
	virtual TBOOL Validate() OVERRIDE;
	virtual void  Invalidate() OVERRIDE;
	virtual TBOOL TryInvalidate() OVERRIDE;
	virtual TBOOL TryValidate() OVERRIDE;
	virtual void  Render( Toshi::TRenderPacket* a_pRenderPacket ) OVERRIDE;

	//-----------------------------------------------------------------------------
	// AGrassShader
	//-----------------------------------------------------------------------------
	virtual AGrassMaterial* CreateMaterial( const TCHAR* a_szName ) OVERRIDE;
	virtual AGrassMesh*     CreateMesh( const TCHAR* a_szName ) OVERRIDE;

private:
	void UpdateAnimation();
	void RenderInstanced( class AGrassMeshHAL* a_pMesh, Toshi::TIndexPoolResource* a_pIndexPool, const Toshi::TIndexBlockResource::HALBuffer& a_rIndexBuffer,
	                      const Toshi::TVertexBlockResource::HALBuffer& a_rVertexBuffer );

private:
	Toshi::TOrderTable  m_oOrderTable;
	GLuint m_uiProgram;
	GLuint m_uiProgramInstanced = 0; // 0: every layer is a draw of its own

	// The texture stages the instanced draws use besides stage 0, restored after the flush
	Toshi::TRenderGLInterface::TEXTURESTAGE m_aSavedStages[ MAX_LAYERS ];
	TBOOL                                   m_bStagesSaved = TFALSE;
};
