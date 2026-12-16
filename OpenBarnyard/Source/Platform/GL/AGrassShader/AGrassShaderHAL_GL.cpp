#include "pch.h"
#include "AGrassShaderHAL_GL.h"
#include "AGrassMaterialHAL_GL.h"
#include "AGrassMeshHAL_GL.h"
#include "Cameras/ACameraManager.h"
#ifdef TOSHI_SKU_SWITCH
#  include "Platform/Switch/TSwitch.h"
#endif
#include "Assets/AModelLoader.h"
#include "Platform/GL/AWorldShader/AWorldShader_GL.h"

#include <Toshi/TScheduler.h>
#include <Platform/GL/TRenderInterface_GL.h>
#include <Platform/GL/TRenderContext_GL.h>
#include <Platform/GL/TVertexBlockResource_GL.h>
#include <Platform/GL/TVertexPoolResource_GL.h>
#include <Platform/GL/TIndexBlockResource_GL.h>
#include <Platform/GL/TIndexPoolResource_GL.h>
#include <Platform/GL/TTextureResourceHAL_GL.h>

//-----------------------------------------------------------------------------
// Enables memory debugging.
// Note: Should be the last include!
//-----------------------------------------------------------------------------
#include <Core/TMemoryDebugOn.h>

TOSHI_NAMESPACE_USING

TDEFINE_CLASS( AGrassShaderHAL );

MODAPI TTextureResourceHAL* g_pGrassShaderTerrainTexture = TNULL;
static TVector3      g_vecAnimationDataOffset;
static TVector4      g_vecAnimOffset;
static const TFLOAT  g_fAnimationSpeed = 2.25f;

// Barnyard-NX: the layers of a mesh are drawn top shell first, the base last (deko3d.ini grassfronttoback=0: the
// original order, base first). The grass is alpha tested, depth tested and written and not blended, so the image is
// the same in either order; front to back, the lower layers fail the depth test behind the blades above them and
// write nothing (at 4x MSAA, four samples of colour and depth each). Only used when IsDrawOrderFree()
static TBOOL s_bGrassFrontToBack = TTRUE;

// AGrassShader_D3D8_Win.vsh and the texture stages of the grass
static const TCHAR s_szGrassShader[] = R"(
layout( std140 ) uniform Constants
{
	mat4 g_mModelViewProjection;
	vec4 g_vAmbientColour;
	vec4 g_vShadowColour;
	vec4 g_vOne;
	vec4 g_vLayerOffset; // how far the layer is pushed along the normal
	vec4 g_vAnimation;   // wind (xyz), UV scale of the layer (w)
	vec4 g_vAlphaTest;
	vec4 g_vFog;         // enabled, start, end
	vec4 g_vFogColour;
	vec4 g_vStages;      // texture of stage 0
#ifdef INSTANCED
	vec4 g_aLayers[ 12 ]; // per layer (instance): offset, then x: UV scale, y: texture stage on
#endif
};

#ifdef VERTEX_SHADER

layout( location = 0 ) in vec3 a_vPosition;
layout( location = 1 ) in vec3 a_vNormal;
layout( location = 2 ) in vec3 a_vLighting;
layout( location = 3 ) in vec2 a_vUV;

out vec4 v_vColour;
out vec2 v_vUV;
#  ifdef VERTEX_FOG
out float v_fFog;
#  endif

#  ifdef INSTANCED
flat out int v_iLayer;
#  endif

void main()
{
#  ifdef INSTANCED
	// The layer of this instance: 0 the base, 1 to 5 the shells, as the draws of every layer had them
	vec4 vLayerOffset = g_aLayers[ gl_InstanceID * 2 ];
	vec4 vAnimation   = vec4( g_vAnimation.xyz, g_aLayers[ gl_InstanceID * 2 + 1 ].x );
	v_iLayer          = gl_InstanceID;
#  else
	vec4 vLayerOffset = g_vLayerOffset;
	vec4 vAnimation   = g_vAnimation;
#  endif

	vec4 vPosition = vec4( a_vNormal, 1.0 ) * vLayerOffset;
	vPosition += vAnimation * vLayerOffset;
	vPosition += vec4( a_vPosition, 1.0 );

	vec4 vLighting = vec4( a_vLighting, 1.0 );
	vec4 vColour   = vLighting * g_vAmbientColour + ( g_vOne - vLighting ) * g_vShadowColour;
	vColour.w      = g_vOne.w;

	gl_Position = ToClipSpace( vPosition * g_mModelViewProjection );
	v_vColour   = saturate( vColour );
	v_vUV       = a_vUV * vAnimation.w;
#  ifdef VERTEX_FOG
	v_fFog = FogFactor( gl_Position.w, g_vFog );
#  endif
}

#else

in vec4 v_vColour;
in vec2 v_vUV;
#  ifdef VERTEX_FOG
in float v_fFog;
#    define FOG_FACTOR v_fFog
#  else
#    define FOG_FACTOR ( ( g_vFog.z - 1.0 / gl_FragCoord.w ) / ( g_vFog.z - g_vFog.y ) )
#  endif

#  if !defined( INSTANCED ) || !defined( SAMPLER_ARRAY )
uniform sampler2D g_Texture0;
#  endif

#  ifdef INSTANCED
flat in int v_iLayer;

#    ifdef SAMPLER_ARRAY
// deko3d: the six stages as one array, so an instance's layer picks its texture with one fetch (a bindless handle
// read from the stage's texture constants) instead of a switch over six samplers
uniform sampler2D g_aTextures[ 6 ];
#    else
// The shell layers' textures, sampled like stage 0
uniform sampler2D g_Texture1;
uniform sampler2D g_Texture2;
uniform sampler2D g_Texture3;
uniform sampler2D g_Texture4;
uniform sampler2D g_Texture5;
#    endif
#  endif

void main()
{
	vec4 vColour = v_vColour;

	// D3DTOP_MODULATE
#  ifdef INSTANCED
	// Every fragment of a primitive has the same layer, so each quad takes one branch
	if ( g_aLayers[ v_iLayer * 2 + 1 ].y != 0.0 )
	{
#    ifdef SAMPLER_ARRAY
		vec4 vTexel = texture( g_aTextures[ v_iLayer ], v_vUV );
#    else
		vec4 vTexel;
		switch ( v_iLayer )
		{
			case 0: vTexel = texture( g_Texture0, v_vUV ); break;
			case 1: vTexel = texture( g_Texture1, v_vUV ); break;
			case 2: vTexel = texture( g_Texture2, v_vUV ); break;
			case 3: vTexel = texture( g_Texture3, v_vUV ); break;
			case 4: vTexel = texture( g_Texture4, v_vUV ); break;
			default: vTexel = texture( g_Texture5, v_vUV ); break;
		}
#    endif
		vColour = saturate( vTexel * vColour );
	}
#  else
	if ( g_vStages.x != 0.0 )
		vColour = saturate( texture( g_Texture0, v_vUV ) * vColour );
#  endif

	AlphaTest( vColour.a, g_vAlphaTest );

	// D3DFOG_LINEAR
	if ( g_vFog.x != 0.0 )
		vColour.rgb = mix( g_vFogColour.rgb, vColour.rgb, saturate( FOG_FACTOR ) );

	o_vColour = vColour;
}

#endif
)";

static const TGLVertexAttribute s_aInputAttributes[] = {
	{ 0, 0, 3, GL_FALSE, GL_FLOAT, offsetof( WorldVertex, Position ) },
	{ 1, 0, 3, GL_FALSE, GL_FLOAT, offsetof( WorldVertex, Normal ) },
	{ 2, 0, 3, GL_FALSE, GL_FLOAT, offsetof( WorldVertex, Color ) },
	{ 3, 0, 2, GL_FALSE, GL_FLOAT, offsetof( WorldVertex, UV ) },
};

static const TGLInputLayout s_oInputLayout = { s_aInputAttributes, TARRAYSIZE( s_aInputAttributes ) };

AGrassShaderHAL::AGrassShaderHAL()
    : m_uiProgram( 0 )
{
}

AGrassShaderHAL::~AGrassShaderHAL()
{
}

void AGrassShaderHAL::Flush()
{
	Validate();

	auto pRender         = TRenderGLInterface::Interface();
	auto pCurrentContext = TRenderContextGL::Upcast( pRender->GetCurrentContext() );

	pRender->SetTextureMinFilter( 0, TRenderGLInterface::TEXTUREFILTER_LINEAR );
	pRender->SetTextureMagFilter( 0, TRenderGLInterface::TEXTUREFILTER_LINEAR );
	pRender->SetTextureMipFilter( 0, TRenderGLInterface::TEXTUREFILTER_POINT );
	pRender->SetTextureOp( TRenderGLInterface::TEXTUREOP_MODULATE );
	pRender->SetFixedFunctionShader();

	pRender->SetTransform( TRenderGLInterface::TRANSFORM_PROJECTION, pCurrentContext->GetProjectionMatrix() );
	pRender->SetTransform( TRenderGLInterface::TRANSFORM_VIEW, TMatrix44::IDENTITY );

	pRender->SetAlphaBlendEnable( TFALSE );
	pRender->SetAlphaTestEnable( TTRUE );
	pRender->SetAlphaRef( 1 );
	pRender->SetAlphaFunc( GL_GREATER );

	m_oOrderTable.Render();
	pRender->SetAlphaTestEnable( TFALSE );
}

void AGrassShaderHAL::StartFlush()
{
	if ( IsValidated() )
	{
		auto pRender = TRenderGLInterface::Interface();

		pRender->SetTextureAddress( 0, ADDRESSINGMODE_WRAP );
		pRender->SetShaders( m_uiProgramInstanced ? m_uiProgramInstanced : m_uiProgram, &s_oInputLayout );

		if ( m_uiProgramInstanced && !m_bStagesSaved )
		{
			for ( TINT i = 0; i < MAX_LAYERS; i++ )
				pRender->GetTextureStage( 1 + i, m_aSavedStages[ i ] );

			m_bStagesSaved = TTRUE;
		}

		AWorldShaderHAL*          pWorldShader    = TSTATICCAST( AWorldShaderHAL, AWorldShader::GetSingleton() );
		TVector4                  vecShadowColor  = pWorldShader->GetShadowColour();
		TVector4                  vecAmbientColor = pWorldShader->GetAmbientColour();
		static constexpr TVector4 vecColor        = TVector4( 1.0f, 1.0f, 1.0f, 1.0f );

		pRender->SetVec4InVSBuffer( CONSTANT_AMBIENT, &vecAmbientColor );
		pRender->SetVec4InVSBuffer( CONSTANT_SHADOW, &vecShadowColor );
		pRender->SetVec4InVSBuffer( CONSTANT_ONE, &vecColor );

		pRender->SetZWriteEnable( TTRUE );
		pRender->SetAlphaTestEnable( TTRUE );
		pRender->SetAlphaBlendEnable( TFALSE );
		pRender->SetAlphaFunc( GL_GREATER );
		pRender->SetTextureOp( TRenderGLInterface::TEXTUREOP_MODULATE );

		UpdateAnimation();
	}
}

void AGrassShaderHAL::EndFlush()
{
	auto pRender = TRenderGLInterface::Interface();

	// The stages the shell layers used are as before the flush again
	if ( m_bStagesSaved )
	{
		for ( TINT i = 0; i < MAX_LAYERS; i++ )
			pRender->SetTextureStage( 1 + i, m_aSavedStages[ i ] );

		m_bStagesSaved = TFALSE;
	}

	pRender->SetFogEnable( TFALSE );
	pRender->SetAlphaBlendEnable( TTRUE );
}

TBOOL AGrassShaderHAL::Create()
{
	m_oOrderTable.Create( this, -2000 );
	AGrassShader::Create();

	return Validate();
}

TBOOL AGrassShaderHAL::Validate()
{
	if ( IsValidated() )
		return TTRUE;

	m_uiProgram = TRenderGLInterface::CompileProgram( s_szGrassShader );

	if ( !m_uiProgram )
	{
		TASSERT( !"Couldn't create the shaders" );
		return TFALSE;
	}

#ifdef TOSHI_SKU_SWITCH
	s_bGrassFrontToBack = Switch_GetIniInt( "grassfronttoback", 1 ) != 0;
#endif

	// Barnyard-NX: the base and shell layers of a mesh in one instanced draw (deko3d.ini grassinstancing=1). Off by
	// default: a draw a layer is less GPU time on the console (open world 579 -> 283 late refreshes in 7 minutes)
#ifdef TOSHI_SKU_SWITCH
	if ( Switch_GetIniInt( "grassinstancing", 0 ) )
#endif
		m_uiProgramInstanced = TRenderGLInterface::CompileProgram( s_szGrassShader, "#define INSTANCED\n" );

	return AGrassShader::Validate();
}

void AGrassShaderHAL::Invalidate()
{
	if ( IsValidated() )
	{
		TRenderGLInterface::DestroyProgram( m_uiProgram );
		m_uiProgram = 0;

		if ( m_uiProgramInstanced )
			TRenderGLInterface::DestroyProgram( m_uiProgramInstanced );

		m_uiProgramInstanced = 0;

		AGrassShader::Invalidate();
	}
}

TBOOL AGrassShaderHAL::TryInvalidate()
{
	Invalidate();
	return TTRUE;
}

TBOOL AGrassShaderHAL::TryValidate()
{
	Validate();
	return TTRUE;
}

static void DrawGrassLayer( TIndexPoolResource* a_pIndexPool, const TIndexBlockResource::HALBuffer& a_rIndexBuffer, const TVertexBlockResource::HALBuffer& a_rVertexBuffer )
{
	auto pRender = TRenderGLInterface::Interface();

	TVector4 vFog;
	TVector4 vFogColour;
	pRender->GetFogParams( vFog, vFogColour );

	const TVector4 vAlphaTest = pRender->GetAlphaTestParams();
	const TVector4 vStages( pRender->GetTexture( 0 ) ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f );
	pRender->SetVec4InVSBuffer( AGrassShaderHAL::CONSTANT_ALPHATEST, &vAlphaTest );
	pRender->SetVec4InVSBuffer( AGrassShaderHAL::CONSTANT_FOG, &vFog );
	pRender->SetVec4InVSBuffer( AGrassShaderHAL::CONSTANT_FOGCOLOUR, &vFogColour );
	pRender->SetVec4InVSBuffer( AGrassShaderHAL::CONSTANT_STAGES, &vStages );

	pRender->DrawIndexed(
	    GL_TRIANGLE_STRIP,
	    a_pIndexPool->GetNumIndices(),
	    a_rIndexBuffer.pIndexBuffer,
	    a_rIndexBuffer.uiIndexOffset * sizeof( TIndexType ),
	    GL_UNSIGNED_SHORT,
	    a_rVertexBuffer.apVertexBuffers[ 0 ],
	    sizeof( WorldVertex ),
	    a_rVertexBuffer.uiVertexOffset * sizeof( WorldVertex )
	);
}

void AGrassShaderHAL::Render( Toshi::TRenderPacket* a_pRenderPacket )
{
	AGrassMeshHAL* pMesh;

	if ( a_pRenderPacket && ( pMesh = TSTATICCAST( AGrassMeshHAL, a_pRenderPacket->GetMesh() ), pMesh != TNULL ) )
	{
		auto pRender         = TRenderGLInterface::Interface();
		auto pCurrentContext = TRenderContextGL::Upcast( pRender->GetCurrentContext() );

		TMatrix44 matMVP;
		matMVP.Multiply( pCurrentContext->GetProjectionMatrix(), a_pRenderPacket->GetModelViewMatrix() );

		TMatrix44 matMVPTransposed;
		matMVPTransposed.Transpose( matMVP );
		pRender->SetVec4InVSBuffer( CONSTANT_MVP, &matMVPTransposed, 4 );

		TVertexBlockResource::HALBuffer oVertexBuffer;
		TVertexPoolResource*            pVertexPool = TSTATICCAST( TVertexPoolResource, pMesh->GetVertexPool() );
		pVertexPool->GetHALBuffer( &oVertexBuffer );

		TIndexBlockResource::HALBuffer oIndexBuffer;
		TIndexPoolResource*            pIndexPool = TSTATICCAST( TIndexPoolResource, pMesh->GetSubMesh( 0 )->pIndexPool );
		pIndexPool->GetHALBuffer( &oIndexBuffer );

		if ( m_uiProgramInstanced )
		{
			RenderInstanced( pMesh, pIndexPool, oIndexBuffer, oVertexBuffer );
			return;
		}

		TVector4 vecOffset = TVector4( 0.0f, 0.0f, 0.0f, 0.0f );
		g_vecAnimOffset.w  = 1.0f;

		ACamera* pCamera   = ACameraManager::GetSingleton()->GetCurrentCamera();
		TVector4 vecCamPos = pCamera->GetMatrix().GetTranslation();

		// Transform coordinates to the actual world position, since they are exported rotated
		TVector4 vecMeshBounding;
		vecMeshBounding.x = pMesh->GetCellMeshSphere()->m_BoundingSphere.AsVector4().x;
		vecMeshBounding.y = -pMesh->GetCellMeshSphere()->m_BoundingSphere.AsVector4().z;
		vecMeshBounding.z = pMesh->GetCellMeshSphere()->m_BoundingSphere.AsVector4().y;
		vecMeshBounding.w = pMesh->GetCellMeshSphere()->m_BoundingSphere.GetRadius();

		TFLOAT fDistanceToCamera = TVector4::DistanceXZ( vecMeshBounding, vecCamPos ) - vecMeshBounding.w;

		// The shells' offsets, added up step by step as the original does
		constexpr TINT MAX_LAYERS = 5;
		TINT           iNumLayers = 0;
		TVector4       aOffsets[ MAX_LAYERS + 1 ];
		aOffsets[ 0 ] = vecOffset;

		if ( fDistanceToCamera <= 100.0f )
		{
			iNumLayers = MAX_LAYERS;

			if ( fDistanceToCamera > 20.0f )
			{
				iNumLayers = ( fDistanceToCamera >= 50.0f ) ?
				    1 :
				    MAX_LAYERS - 1 - TMath::Min( TINT( ( fDistanceToCamera - 20.0f ) / 10.0f ), MAX_LAYERS - 2 );
			}

			TFLOAT fStepSize = 0.25f / iNumLayers;

			for ( TINT i = 1; i <= iNumLayers; i++ )
			{
				vecOffset.x += fStepSize;
				vecOffset.y += fStepSize;
				vecOffset.z += fStepSize;
				aOffsets[ i ] = vecOffset;
			}
		}

		// Layer 0 is the base (the terrain texture, UV scale 1), 1 to iNumLayers the shells (UV scale 2)
		const TBOOL bFrontToBack = s_bGrassFrontToBack && iNumLayers > 0 && pRender->IsDrawOrderFree();

		for ( TINT j = 0; j <= iNumLayers; j++ )
		{
			const TINT i = bFrontToBack ? ( j == iNumLayers ? 0 : iNumLayers - j ) : j;

			g_vecAnimOffset.w = i == 0 ? 1.0f : 2.0f;
			pRender->SetTexture( 0, i == 0 ? g_pGrassShaderTerrainTexture->GetGLTexture() : g_aGrassLayers[ i ]->GetGLTexture() );
			pRender->SetVec4InVSBuffer( CONSTANT_ANIMATION, &g_vecAnimOffset );
			pRender->SetVec4InVSBuffer( CONSTANT_LAYER, &aOffsets[ i ] );
			DrawGrassLayer( pIndexPool, oIndexBuffer, oVertexBuffer );
		}

		// As the original leaves them: the last shell's texture and UV scale
		if ( bFrontToBack )
		{
			g_vecAnimOffset.w = 2.0f;
			pRender->SetTexture( 0, g_aGrassLayers[ iNumLayers ]->GetGLTexture() );
		}
		else if ( iNumLayers > 0 )
			g_vecAnimOffset.w = 2.0f;
	}
}

// Barnyard-NX: the layers of AGrassShaderHAL::Render in one draw, an instance a layer: the same offsets (added up step
// by step as there), UV scales, textures and constants, and the instances are drawn in the layers' order
void AGrassShaderHAL::RenderInstanced( AGrassMeshHAL* a_pMesh, TIndexPoolResource* a_pIndexPool, const TIndexBlockResource::HALBuffer& a_rIndexBuffer, const TVertexBlockResource::HALBuffer& a_rVertexBuffer )
{
	auto pRender = TRenderGLInterface::Interface();

	TVector4 aLayers[ ( 1 + MAX_LAYERS ) * 2 ];
	TINT     iNumInstances = 1;

	// The base layer: the terrain texture, no offset
	TVector4 vecOffset   = TVector4( 0.0f, 0.0f, 0.0f, 0.0f );
	g_vecAnimOffset.w    = 1.0f;
	TRenderGLInterface::TEXTURESTAGE oStage0;
	pRender->SetTexture( 0, g_pGrassShaderTerrainTexture->GetGLTexture() );
	pRender->GetTextureStage( 0, oStage0 );
	aLayers[ 0 ] = vecOffset;
	aLayers[ 1 ] = TVector4( g_vecAnimOffset.w, oStage0.uiTexture ? 1.0f : 0.0f, 0.0f, 0.0f );

	ACamera* pCamera   = ACameraManager::GetSingleton()->GetCurrentCamera();
	TVector4 vecCamPos = pCamera->GetMatrix().GetTranslation();

	TVector4 vecMeshBounding;
	vecMeshBounding.x = a_pMesh->GetCellMeshSphere()->m_BoundingSphere.AsVector4().x;
	vecMeshBounding.y = -a_pMesh->GetCellMeshSphere()->m_BoundingSphere.AsVector4().z;
	vecMeshBounding.z = a_pMesh->GetCellMeshSphere()->m_BoundingSphere.AsVector4().y;
	vecMeshBounding.w = a_pMesh->GetCellMeshSphere()->m_BoundingSphere.GetRadius();

	TFLOAT fDistanceToCamera = TVector4::DistanceXZ( vecMeshBounding, vecCamPos ) - vecMeshBounding.w;

	if ( fDistanceToCamera <= 100.0f )
	{
		TINT iNumLayers = MAX_LAYERS;

		if ( fDistanceToCamera > 20.0f )
		{
			iNumLayers = ( fDistanceToCamera >= 50.0f ) ?
			    1 :
			    MAX_LAYERS - 1 - TMath::Min( TINT( ( fDistanceToCamera - 20.0f ) / 10.0f ), MAX_LAYERS - 2 );
		}

		g_vecAnimOffset.w = 2.0f;
		TFLOAT fStepSize  = 0.25f / iNumLayers;

		for ( TINT i = 1; i <= iNumLayers; i++ )
		{
			// The shell's texture on stage i, sampled like stage 0
			TRenderGLInterface::TEXTURESTAGE oStage = oStage0;
			oStage.uiTexture                        = g_aGrassLayers[ i ]->GetGLTexture();
			pRender->SetTextureStage( i, oStage );

			vecOffset.x += fStepSize;
			vecOffset.y += fStepSize;
			vecOffset.z += fStepSize;
			aLayers[ i * 2 ]     = vecOffset;
			aLayers[ i * 2 + 1 ] = TVector4( g_vecAnimOffset.w, oStage.uiTexture ? 1.0f : 0.0f, 0.0f, 0.0f );
			iNumInstances++;
		}

	}

	TVector4 vFog;
	TVector4 vFogColour;
	pRender->GetFogParams( vFog, vFogColour );

	const TVector4 vAlphaTest = pRender->GetAlphaTestParams();
	const TVector4 vStages( pRender->GetTexture( 0 ) ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f );
	pRender->SetVec4InVSBuffer( CONSTANT_ANIMATION, &g_vecAnimOffset );
	pRender->SetVec4InVSBuffer( CONSTANT_LAYER, &vecOffset );
	pRender->SetVec4InVSBuffer( CONSTANT_ALPHATEST, &vAlphaTest );
	pRender->SetVec4InVSBuffer( CONSTANT_FOG, &vFog );
	pRender->SetVec4InVSBuffer( CONSTANT_FOGCOLOUR, &vFogColour );
	pRender->SetVec4InVSBuffer( CONSTANT_STAGES, &vStages );
	pRender->SetVec4InVSBuffer( CONSTANT_LAYERS, aLayers, iNumInstances * 2 );
	pRender->SetConstantUploadLimit( CONSTANT_LAYERS + iNumInstances * 2 );

	// Front to back: instance k draws layer iNumInstances - 1 - k (the top shell first, the base last), with its
	// constants and its texture on stage k; the stages all have stage 0's filtering and addressing
	const TBOOL bFrontToBack = s_bGrassFrontToBack && iNumInstances > 1 && pRender->IsDrawOrderFree();

	if ( bFrontToBack )
	{
		TVector4 aForward[ ( 1 + MAX_LAYERS ) * 2 ];
		for ( TINT i = 0; i < iNumInstances * 2; i++ )
			aForward[ i ] = aLayers[ i ];

		for ( TINT k = 0; k < iNumInstances; k++ )
		{
			const TINT i = iNumInstances - 1 - k;
			aLayers[ k * 2 ]     = aForward[ i * 2 ];
			aLayers[ k * 2 + 1 ] = aForward[ i * 2 + 1 ];

			TRenderGLInterface::TEXTURESTAGE oStage = oStage0;
			if ( i > 0 ) oStage.uiTexture = g_aGrassLayers[ i ]->GetGLTexture();
			pRender->SetTextureStage( k, oStage );
		}

		pRender->SetVec4InVSBuffer( CONSTANT_LAYERS, aLayers, iNumInstances * 2 );
	}
	else
	{
		// Stage 0 has the terrain texture for the base layer
		pRender->SetTexture( 0, oStage0.uiTexture );
	}

	pRender->DrawIndexedInstanced(
	    GL_TRIANGLE_STRIP,
	    a_pIndexPool->GetNumIndices(),
	    a_rIndexBuffer.pIndexBuffer,
	    a_rIndexBuffer.uiIndexOffset * sizeof( TIndexType ),
	    GL_UNSIGNED_SHORT,
	    a_rVertexBuffer.apVertexBuffers[ 0 ],
	    sizeof( WorldVertex ),
	    a_rVertexBuffer.uiVertexOffset * sizeof( WorldVertex ),
	    iNumInstances
	);

	// As the last layer's draw leaves stage 0
	if ( bFrontToBack )
		pRender->SetTextureStage( 0, oStage0 );
	if ( iNumInstances > 1 )
		pRender->SetTexture( 0, g_aGrassLayers[ iNumInstances - 1 ]->GetGLTexture() );
}

AGrassMaterial* AGrassShaderHAL::CreateMaterial( const TCHAR* a_szName )
{
	Validate();

	AGrassMaterialHAL* pMaterial = new AGrassMaterialHAL();
	pMaterial->SetShader( this );

	m_oOrderTable.RegisterMaterial( pMaterial );
	return pMaterial;
}

AGrassMesh* AGrassShaderHAL::CreateMesh( const TCHAR* a_szName )
{
	Validate();

	AGrassMeshHAL* pMesh = new AGrassMeshHAL();
	pMesh->SetOwnerShader( this );

	return pMesh;
}

void AGrassShaderHAL::UpdateAnimation()
{
	TFLOAT fCurrentTime = g_oSystemManager.GetScheduler()->GetTotalTime();

	TVector3 vecAnim = TVector3(
	    fCurrentTime * 0.70f * g_fAnimationSpeed,
	    fCurrentTime * 0.92f * g_fAnimationSpeed,
	    fCurrentTime * 0.20f * g_fAnimationSpeed
	);

	TMath::NormaliseAngle( vecAnim.x );
	TMath::NormaliseAngle( vecAnim.y );
	TMath::NormaliseAngle( vecAnim.z );

	g_vecAnimationDataOffset.x = TMath::Sin( vecAnim.x );
	g_vecAnimationDataOffset.y = TMath::Sin( vecAnim.y );
	g_vecAnimationDataOffset.z = TMath::Sin( vecAnim.z );
	g_vecAnimationDataOffset.Multiply( 0.075f );

	g_vecAnimOffset.x = g_vecAnimationDataOffset.x;
	g_vecAnimOffset.y = g_vecAnimationDataOffset.y;
	g_vecAnimOffset.z = g_vecAnimationDataOffset.z;
}
