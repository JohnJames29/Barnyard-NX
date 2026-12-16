// Barnyard-NX: TRenderGLInterface drawn with deko3d (BNX_RENDERER=deko3d). The engine-facing parts are the GL
// renderer's (Toshi/Source/Platform/GL/TRenderInterface_GL.cpp); the deko3d back end follows them.
#include "ToshiPCH.h"
#include "Platform/GL/TModel_GL.h"
#include "Platform/GL/TRenderCapture_GL.h"
#include "Platform/GL/TRenderContext_GL.h"
#include "Platform/GL/TRenderAdapter_GL.h"
#include "Platform/GL/TRenderInterface_GL.h"
#include "Platform/GL/TDebugText_GL.h"
#include "Platform/GL/TTextureFactoryHAL_GL.h"
#include "Platform/GL/TTextureResourceHAL_GL.h"
#include "Platform/Switch/TSwitch.h"

#include "Render/TShader.h"
#include "Toshi/TPrefetch.h"
#include "Input/TInputInterface.h"

#include <switch.h>
#include <deko3d.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>

//-----------------------------------------------------------------------------
// Enables memory debugging.
// Note: Should be the last include!
//-----------------------------------------------------------------------------
#include "Core/TMemoryDebugOn.h"

// Toshi/Source/Platform/Switch/TLegalNotice_Switch.cpp
void Switch_ShowLegalNotice( Toshi::TRenderGLInterface* a_pRenderer );
// Toshi/Source/Platform/Switch/TWindow_Switch.cpp
int Switch_TakeSwapIntervalChange();

extern TBOOL g_bBnxTaskBench; // TScheduler.cpp: per-task CPU timings, with bench

TOSHI_NAMESPACE_START

TDEFINE_CLASS( TRenderGLInterface );

// The GLSL below is the GL renderer's, word for word: nx/tools/dk_shaders.py compiles these strings, and
// CompileProgram finds the result by a hash of the text

// Prepended to every shader
static const TCHAR s_szShaderCommon[] = R"(
precision highp float;
precision highp int;

#define saturate( X ) clamp( X, 0.0, 1.0 )

// The linear fog's factor, ( end - w ) / ( end - start ), is computed at each vertex and interpolated instead of at
// each pixel from 1 / gl_FragCoord.w. It is an affine function of the clip w, so the perspective-correct
// interpolation gives the same value the pixel computed, without a reciprocal and a divide a pixel
#define VERTEX_FOG

// Shaders that choose between texture stages may index them as one sampler array: Maxwell reads the texture handle
// from the stage's constants (a bindless fetch), one texture operation instead of one a stage
#define SAMPLER_ARRAY

#ifdef VERTEX_SHADER

// The factor a vertex at clip w passes to the pixels (VERTEX_FOG); a fog that starts where it ends fogs everything
// past its end, as the pixels' infinite factors did
float FogFactor( float a_fW, vec4 a_vFog )
{
	float fRange = a_vFog.z - a_vFog.y;
	return ( a_vFog.z - a_fW ) * ( fRange != 0.0 ? 1.0 / fRange : 1e30 );
}

layout( std140 ) uniform ViewportConstants
{
	vec4 g_vHalfPixel;
};

// D3D8's pixel centres are on integer coordinates and its depth range is 0 to 1
vec4 ToClipSpace( vec4 a_vPosition )
{
	return vec4( a_vPosition.xy + g_vHalfPixel.xy * a_vPosition.w, a_vPosition.z * 2.0 - a_vPosition.w, a_vPosition.w );
}

#else

out vec4 o_vColour;

#ifdef NO_ALPHA_TEST

#define AlphaTest( FALPHA, VPARAMS )

#else

// Discards the pixel when a_fAlpha fails the alpha test of TRenderGLInterface::GetAlphaTestParams
void AlphaTest( float a_fAlpha, vec4 a_vParams )
{
	float fRef = a_vParams.y;

	// x is a mask of where the alpha passes: 1 below the reference, 2 at it, 4 above it (the GL function less
	// GL_NEVER: NEVER 0 ... ALWAYS 7; 7 with the test off). An alpha that compares as none of these (NaN) passes only
	// where != does: NOTEQUAL and ALWAYS, the masks with 1 and 4. The same result as testing each function
	uint uMask = uint( a_vParams.x );
	uint uCase = a_fAlpha < fRef ? 1u : ( a_fAlpha == fRef ? 2u : ( a_fAlpha > fRef ? 4u : 5u ) );

	if ( ( uMask & uCase ) != uCase ) discard;
}

#endif

#endif
)";

static const TCHAR s_szFixedFunctionShader[] = R"(
layout( std140 ) uniform Constants
{
	layout( row_major ) mat4 g_mWorldViewProjection;
	vec4 g_vParams; // alpha test (xyz), modulate with the texture (w)
};

#ifdef VERTEX_SHADER

layout( location = 0 ) in vec3 a_vPosition;
layout( location = 1 ) in vec4 a_vColour;
layout( location = 2 ) in vec2 a_vUV;

out vec4 v_vColour;
out vec2 v_vUV;

void main()
{
	gl_Position = ToClipSpace( vec4( a_vPosition, 1.0 ) * g_mWorldViewProjection );
	v_vColour   = a_vColour.bgra;
	v_vUV       = a_vUV;
}

#else

in vec4 v_vColour;
in vec2 v_vUV;

uniform sampler2D g_Texture0;

void main()
{
	vec4 vColour = v_vColour;

	if ( g_vParams.w != 0.0 )
		vColour *= texture( g_Texture0, v_vUV );

	AlphaTest( vColour.a, g_vParams );
	o_vColour = vColour;
}

#endif
)";

struct FixedFunctionVertex
{
	TFLOAT  aPosition[ 3 ];
	TUINT32 uiColour;
	TFLOAT  aUV[ 2 ];
};

static const TGLVertexAttribute s_aFixedFunctionAttributes[] = {
	{ 0, 0, 3, GL_FALSE, GL_FLOAT, 0 },
	{ 1, 0, 4, GL_TRUE, GL_UNSIGNED_BYTE, 12 },
	{ 2, 0, 2, GL_FALSE, GL_FLOAT, 16 },
};

const TGLInputLayout TRenderGLInterface::ms_oFixedFunctionLayout  = { s_aFixedFunctionAttributes, 3 };
const TGLInputLayout TRenderGLInterface::ms_oPositionColourLayout = { s_aFixedFunctionAttributes, 2 };

void TRenderInterface::BeginEndSceneHAL()
{
}

TRenderGLInterface::TRenderGLInterface()
{
	m_fPixelAspectRatio                  = 1.0f;
	m_pDevice                            = TNULL;
	m_oDisplayParams.uiWidth             = 640; // Default width
	m_oDisplayParams.uiHeight            = 480; // Default height
	m_oDisplayParams.uiColourDepth       = 32;  // Default color depth
	m_oDisplayParams.eDepthStencilFormat = DEPTHSTENCILFORMAT_D16;
	m_oDisplayParams.bWindowed           = TTRUE;
	m_fBrightness                        = 0.5f;
	m_fSaturate                          = 0.5f;
	m_bExited                            = TFALSE;
	m_bFailed                            = TFALSE;
	m_fnOnDeviceLostCallback             = TNULL;
	m_fnOnDeviceFoundCallback            = TNULL;
	m_fContrast                          = 0.583012f;
	m_fGamma                             = 0.420849f;
	m_bEnableColourCorrection            = TTRUE;

	m_pPendingCapture    = TNULL;
	m_uiBackBufferWidth  = 0;
	m_uiBackBufferHeight = 0;
	m_uiVertexArray      = 0;
	m_pVertexArrays       = TNULL;
	m_uiNumVertexArrays   = 0;
	m_pAppliedVertexArray = TNULL;
	m_bImmediateDraw      = TFALSE;
	TUtil::MemClear( m_aViewport, sizeof( m_aViewport ) );

	m_uiCurrentProgram     = 0;
	m_uiCurrentNoAlphaTestProgram = 0;
	m_pCurrentLayout       = TNULL;
	m_uiCurrentIndexBuffer = 0;
	m_eCurrentIndexFormat  = GL_UNSIGNED_SHORT;
	m_uiCurrentIndexOffset = 0;
	TUtil::MemClear( m_auiCurrentVertexBuffers, sizeof( m_auiCurrentVertexBuffers ) );
	TUtil::MemClear( m_auiCurrentStrides, sizeof( m_auiCurrentStrides ) );
	TUtil::MemClear( m_auiCurrentOffsets, sizeof( m_auiCurrentOffsets ) );
	TUtil::MemClear( m_auiCurrentTextures, sizeof( m_auiCurrentTextures ) );
	TUtil::MemClear( m_auiCurrentSamplers, sizeof( m_auiCurrentSamplers ) );

	m_oCurrentBlend.BlendOp           = GL_FUNC_ADD;
	m_oCurrentBlend.BlendOpAlpha      = GL_FUNC_ADD;
	m_oCurrentBlend.SrcBlend          = GL_ONE;
	m_oCurrentBlend.DestBlend         = GL_ZERO;
	m_oCurrentBlend.SrcBlendAlpha     = GL_ONE;
	m_oCurrentBlend.DestBlendAlpha    = GL_ZERO;
	m_oCurrentBlend.bBlendEnable      = TFALSE;
	m_oCurrentBlend.bColorWrite       = TTRUE;
	m_oCurrentBlend.bAlphaWrite       = TTRUE;
	m_oCurrentBlend.fBlendFactorAlpha = 1.0f;

	m_oCurrentDepth.bDepthEnable       = TTRUE;
	m_oCurrentDepth.bDepthWrite        = TTRUE;
	m_oCurrentDepth.DepthFunc          = GL_LEQUAL;
	m_oCurrentDepth.bStencilEnable     = TFALSE;
	m_oCurrentDepth.StencilMask        = 0xFF;
	m_oCurrentDepth.StencilFunc        = GL_ALWAYS;
	m_oCurrentDepth.StencilFailOp      = GL_KEEP;
	m_oCurrentDepth.StencilDepthFailOp = GL_KEEP;
	m_oCurrentDepth.StencilPassOp      = GL_KEEP;
	m_oCurrentDepth.uiStencilRef       = 0;

	m_oCurrentRasterizer.eCullMode             = CULL_NONE;
	m_oCurrentRasterizer.bScissorEnable        = TFALSE;
	m_oCurrentRasterizer.iDepthBias            = 0;
	m_oCurrentRasterizer.fSlopeScaledDepthBias = 0.0f;

	m_bStateCacheValid = TFALSE;

	m_pConstantBufferData       = TNULL;
	m_bConstantBufferChanged    = TFALSE;
	m_uiConstantUploadLimit     = 0;
	m_uiNextConstantBuffer      = 0;
	m_uiViewportBuffer          = 0;
	m_uiUploadedConstantSize    = 0;
	m_uiUploadedConstantProgram = 0;

	m_uiNextStripBatchBuffer         = 0;
	m_pStripBatchIndices             = TNULL;
	m_uiStripBatchCount              = 0;
	m_uiStripBatchVertexBuffer       = 0;
	m_uiStripBatchStride             = 0;
	m_uiNextSmallDrawBuffer          = 0;
	m_uiNextBatchDrawBuffer          = 0;
	m_uiImmediateVertexBuffer        = 0;
	m_uiImmediateVertexCurrentOffset = 0;
	m_uiImmediateIndexBuffer         = 0;
	m_uiImmediateIndexCurrentOffset  = 0;

	TUtil::MemClear( m_auiSamplerStates, sizeof( m_auiSamplerStates ) );

	for ( TINT i = 0; i < NUM_TEXTURE_STAGES; i++ )
	{
		m_aAddressU[ i ]   = ADDRESSINGMODE_WRAP;
		m_aAddressV[ i ]   = ADDRESSINGMODE_WRAP;
		m_aMinFilters[ i ] = TEXTUREFILTER_POINT;
		m_aMagFilters[ i ] = TEXTUREFILTER_POINT;
		m_aMipFilters[ i ] = TEXTUREFILTER_NONE;
	}

	m_uiDirtySamplers        = ( 1u << NUM_TEXTURE_STAGES ) - 1;
	m_uiFixedFunctionProgram = 0;
	m_bFixedFunction         = TFALSE;
	m_eTextureOp             = TEXTUREOP_MODULATE;
	m_bAlphaTestEnable       = TFALSE;
	m_eAlphaFunc             = GL_ALWAYS;
	m_uiAlphaRef             = 0;
	m_bFogEnable             = TFALSE;
	m_uiFogColour            = 0;
	m_fFogStart              = 0.0f;
	m_fFogEnd                = 1.0f;
	m_bS3TCSupported         = TFALSE;

	for ( TINT i = 0; i < TRANSFORM_NUMOF; i++ )
		m_aTransforms[ i ] = TMatrix44::IDENTITY;
}

TRenderGLInterface::~TRenderGLInterface()
{
	Destroy();
}

TBOOL TRenderGLInterface::CreateDisplay( const DISPLAYPARAMS& a_rParams )
{
	if ( !TRenderInterface::CreateDisplay() )
	{
		OnInitializationFailureDisplay();
		return TFALSE;
	}

	m_pDevice        = TSTATICCAST( TGLAdapter::Mode::Device, FindDevice( a_rParams ) );
	m_oDisplayParams = a_rParams;

	if ( m_pDevice )
	{
		m_uiBackBufferWidth  = m_oDisplayParams.uiWidth;
		m_uiBackBufferHeight = m_oDisplayParams.uiHeight;

		m_Window.SetDisplayMode( m_uiBackBufferWidth, m_uiBackBufferHeight, m_oDisplayParams.bWindowed, m_oDisplayParams.bBorderless );

		if ( !ResizeBackBuffer() )
		{
			OnInitializationFailureDevice();
			return TFALSE;
		}

		SetDeviceDefaultStates();
		m_Window.CenterCursor( m_uiBackBufferWidth, m_uiBackBufferHeight );

		// Barnyard-NX: legal notice splash before the original intros (once per launch)
		static TBOOL s_bLegalNoticeShown = TFALSE;
		if ( !s_bLegalNoticeShown )
		{
			s_bLegalNoticeShown = TTRUE;
			Switch_ShowLegalNotice( this );
		}

		// Create invalid texture pattern
		TUINT invalidTextureData[ 32 ];
		for ( TINT i = 0; i < 32; i++ )
		{
			invalidTextureData[ i ] = 0xfc1ffc1f;
		}

		auto pTextureFactory = GetSystemResource<TTextureFactoryHAL>( SYSRESOURCE_TEXTUREFACTORY );
		m_pInvalidTexture    = pTextureFactory->CreateTextureFromMemory( invalidTextureData, sizeof( invalidTextureData ), TTexture::TEXTUREFLAGS_UNK0 | TTexture::TEXTUREFLAGS_LAYOUT_5551, 8, 8 );

		EnableColourCorrection( TTRUE );
		m_bDisplayCreated = TTRUE;

		return TTRUE;
	}

	OnInitializationFailureDisplay();
	return TFALSE;
}

TBOOL TRenderGLInterface::DestroyDisplay()
{
	TASSERT( IsDisplayCreated() );
	FlushDyingResources();

	if ( IsDisplayCreated() )
	{
		m_Window.RestoreDisplayMode();
		return TRenderInterface::DestroyDisplay();
	}

	return TTRUE;
}

TBOOL TRenderGLInterface::Update( TFLOAT a_fDeltaTime )
{
	TRenderInterface::Update( a_fDeltaTime );
	m_Window.Update( a_fDeltaTime );

	return !m_bExited;
}

TBOOL TRenderGLInterface::ChangeDisplay( TUINT32 a_uiWidth, TUINT32 a_uiHeight, TBOOL a_bWindowed, TBOOL a_bBorderless )
{
	if ( !IsDisplayCreated() )
		return TFALSE;

	m_oDisplayParams.uiWidth     = a_uiWidth;
	m_oDisplayParams.uiHeight    = a_uiHeight;
	m_oDisplayParams.bWindowed   = a_bWindowed;
	m_oDisplayParams.bBorderless = a_bBorderless;
	m_uiBackBufferWidth          = a_uiWidth;
	m_uiBackBufferHeight         = a_uiHeight;

	m_Window.SetDisplayMode( a_uiWidth, a_uiHeight, a_bWindowed, a_bBorderless );

	return ResizeBackBuffer();
}

TRenderAdapter::Mode::Device* TRenderGLInterface::GetCurrentDevice()
{
	return m_pDevice;
}

TRenderInterface::DISPLAYPARAMS* TRenderGLInterface::GetCurrentDisplayParams()
{
	return &m_oDisplayParams;
}

TBOOL TRenderGLInterface::Create()
{
	return Create( TClassObjectName.GetName() );
}

void TRenderGLInterface::FlushShaders()
{
	Interface()->FlushOrderTables();

	for ( auto it = TShader::sm_oShaderList.GetRootShader(); it != TNULL; it = it->GetNextShader() )
	{
		it->Flush();
	}
}

TBOOL TRenderGLInterface::Destroy()
{
	// NOTE: no IsCreated() assert, the destructor calls this again after ARenderer destroyed the renderer
	if ( IsCreated() )
	{
		FlushDyingResources();
		DestroyAllShaderResources();
		FlushDyingResources();

		DestroySystemResources();
		DestroyDisplay();
		DestroyDeviceObjects();

		m_Window.DestroyContext();
		m_Window.UnregisterWindowClass();

		return TRenderInterface::Destroy();
	}

	return TTRUE;
}

void TRenderGLInterface::RenderIndexPrimitive( TINT a_ePrimitiveType, TINT a_iNumVertices, TINT a_iNumPrimitives, TINT a_pIndices, TINT a_pVertices, TINT a_iVertexStride )
{
	enum PRIMITIVE_
	{
		PRIMITIVE_POINTLIST,
		PRIMITIVE_LINELIST,
		PRIMITIVE_LINESTRIP,
		PRIMITIVE_TRIANGLELIST,
		PRIMITIVE_TRIANGLESTRIP,
		PRIMITIVE_TRIANGLEFAN
	};

	static const GLenum s_aPrimitiveTypes[] = {
		GL_POINTS,
		GL_LINES,
		GL_LINE_STRIP,
		GL_TRIANGLES,
		GL_TRIANGLE_STRIP,
		GL_TRIANGLE_FAN
	};

	TRenderContextGL* pContext = TRenderContextGL::Upcast( GetCurrentContext() );

	SetTransform( TRANSFORM_VIEW, TMatrix44::IDENTITY );
	SetTransform( TRANSFORM_PROJECTION, pContext->GetProjectionMatrix() );
	SetTransform( TRANSFORM_WORLD, pContext->GetModelViewMatrix() );

	// Position and colour
	SetFixedFunctionShader();
	SetPositionColourLayout();

	const TUINT16* pIndices = TREINTERPRETCAST( const TUINT16*, a_pIndices );
	TUINT          uiNumIndices;

	switch ( a_ePrimitiveType )
	{
		case PRIMITIVE_POINTLIST: uiNumIndices = a_iNumPrimitives; break;
		case PRIMITIVE_LINELIST: uiNumIndices = a_iNumPrimitives * 2; break;
		case PRIMITIVE_LINESTRIP: uiNumIndices = a_iNumPrimitives + 1; break;
		case PRIMITIVE_TRIANGLELIST: uiNumIndices = a_iNumPrimitives * 3; break;
		default: uiNumIndices = a_iNumPrimitives + 2; break;
	}

	DrawImmediately( s_aPrimitiveTypes[ a_ePrimitiveType ], uiNumIndices, pIndices, GL_UNSIGNED_SHORT, TREINTERPRETCAST( const void*, a_pVertices ), a_iVertexStride, a_iNumVertices );
}

TFLOAT TRenderGLInterface::GetPixelAspectRatio()
{
	return m_fPixelAspectRatio;
}

TBOOL TRenderGLInterface::SetPixelAspectRatio( TFLOAT a_fPixelAspectRatio )
{
	m_fPixelAspectRatio = a_fPixelAspectRatio;
	return TTRUE;
}

void TRenderGLInterface::FlushOrderTables()
{
	TASSERT( TTRUE == IsInScene() );

	for ( auto it = m_OrderTables.Begin(); it != m_OrderTables.End(); it++ )
	{
		it->Flush();
	}
}

TRenderContext* TRenderGLInterface::CreateRenderContext()
{
	return new TRenderContextGL( this );
}

TRenderCapture* TRenderGLInterface::CreateCapture()
{
	return new TRenderCaptureGL();
}

void TRenderGLInterface::DestroyCapture( TRenderCapture* a_pRenderCapture )
{
	if ( m_pPendingCapture == a_pRenderCapture )
		m_pPendingCapture = TNULL;

	a_pRenderCapture->Destroy();
	delete a_pRenderCapture;
}

void* TRenderGLInterface::CreateUnknown( const TCHAR* a_szName, TINT a_iUnk1, TINT a_iUnk2, TINT a_iUnk3 )
{
	return TNULL;
}

TModel* TRenderGLInterface::CreateModelTMD( TTMD* a_pTMD, TBOOL a_bLoad )
{
	auto pModel = new TModelHAL();

	if ( pModel )
	{
		if ( !pModel->Create( a_pTMD, a_bLoad ) )
		{
			pModel->Delete();
			return TNULL;
		}
	}

	return pModel;
}

TModel* TRenderGLInterface::CreateModelTMDFile( const TCHAR* a_szFilePath, TBOOL a_bLoad )
{
	auto pModel = new TModelHAL();

	if ( pModel )
	{
		if ( !pModel->Create( a_szFilePath, a_bLoad ) )
		{
			pModel->Delete();
			return TNULL;
		}
	}

	return pModel;
}

TModel* TRenderGLInterface::CreateModelTRB( const TCHAR* a_szFilePath, TBOOL a_bLoad, TTRB* a_pAssetTRB, TUINT8 a_ui8FileNameLen )
{
	auto pModel = new TModelHAL();

	if ( pModel )
	{
		if ( !pModel->Create( a_szFilePath, a_bLoad, a_pAssetTRB, a_ui8FileNameLen ) )
		{
			pModel->Delete();
			return TNULL;
		}
	}

	return pModel;
}

TDebugText* TRenderGLInterface::CreateDebugText()
{
	m_pDebugText = InitDebugText( this, 0 );
	return m_pDebugText;
}

void TRenderGLInterface::DestroyDebugText()
{
	if ( m_pDebugText )
	{
		m_pDebugText->Destroy();
		m_pDebugText = TNULL;
	}
}

TBOOL TRenderGLInterface::RecreateDisplay( const DISPLAYPARAMS& a_rDisplayParams )
{
	if ( IsCreated() )
	{
		if ( IsDisplayCreated() )
		{
			OnDeviceLost();
			DestroyDisplay();

			if ( CreateDisplay( a_rDisplayParams ) )
			{
				OnDeviceFound();
				return TTRUE;
			}
		}
	}

	return TFALSE;
}

void TRenderGLInterface::SetContrast( TFLOAT a_fConstrast )
{
	TMath::Clip( a_fConstrast, 0.0f, 1.0f );
	m_fContrast = a_fConstrast;
}

void TRenderGLInterface::SetBrightness( TFLOAT a_fBrightness )
{
	TMath::Clip( a_fBrightness, 0.0f, 1.0f );
	m_fBrightness = a_fBrightness;
}

void TRenderGLInterface::SetGamma( TFLOAT a_fGamma )
{
	TMath::Clip( a_fGamma, 0.0f, 1.0f );
	m_fGamma = a_fGamma;
}

void TRenderGLInterface::SetSaturate( TFLOAT a_fSaturate )
{
	TMath::Clip( a_fSaturate, 0.0f, 1.0f );
	m_fSaturate = a_fSaturate;
}

TFLOAT TRenderGLInterface::GetContrast() const
{
	return m_fContrast;
}

TFLOAT TRenderGLInterface::GetBrightness() const
{
	return m_fBrightness;
}

TFLOAT TRenderGLInterface::GetGamma() const
{
	return m_fGamma;
}

TFLOAT TRenderGLInterface::GetSaturate() const
{
	return m_fSaturate;
}

void TRenderGLInterface::UpdateColourSettings()
{
}

TBOOL TRenderGLInterface::IsCapableColourCorrection()
{
	return TTRUE;
}

void TRenderGLInterface::EnableColourCorrection( TBOOL a_bEnable )
{
	m_bEnableColourCorrection = a_bEnable && IsCapableColourCorrection();
}

void TRenderGLInterface::ForceEnableColourCorrection( TBOOL a_bEnable )
{
	m_bEnableColourCorrection = a_bEnable;
}

TBOOL TRenderGLInterface::IsColourCorrection()
{
	return m_bEnableColourCorrection;
}

void TRenderGLInterface::OnDeviceLost()
{
	g_oSystemManager.Pause( TTRUE );

	if ( TInputInterface* pInputInterface = TInputInterface::GetSingleton() )
	{
		pInputInterface->UnacquireAll();
		pInputInterface->FlushAll();
		pInputInterface->StopAllRepeats();
	}

	if ( m_bFailed )
		return;

	m_bFailed = TTRUE;

	TResource::Recurse(
	    []( TResource* a_pResource, void* a_pUserData ) {
		    a_pResource->TryInvalidate();
		    return TTRUE;
	    },
	    m_Resources.GetRoot()->Child(), TTRUE, TNULL
	);

	if ( m_pDebugText )
		TSTATICCAST( TDebugGLText, m_pDebugText )->OnDeviceLost();

	for ( TShader* pShader = TShader::sm_oShaderList.GetRootShader(); pShader != TNULL; pShader = pShader->GetNextShader() )
		pShader->TryInvalidate();

	if ( m_fnOnDeviceLostCallback )
		m_fnOnDeviceLostCallback();

	FlushDyingResources();
	g_oSystemManager.Pause( TTRUE );
}

void TRenderGLInterface::OnDeviceFound()
{
	if ( m_bFailed == TTRUE )
	{
		TResource::Recurse( []( TResource* a_pResource, void* a_pUserData ) {
			a_pResource->TryValidate();
			return TTRUE;
		},
		                    m_Resources.GetRoot()->Child(), TTRUE, TNULL );

		if ( m_pDebugText )
			TSTATICCAST( TDebugGLText, m_pDebugText )->OnDeviceFound();

		for ( TShader* pShader = TShader::sm_oShaderList.GetRootShader(); pShader != TNULL; pShader = pShader->GetNextShader() )
			pShader->TryValidate();

		if ( m_fnOnDeviceFoundCallback )
			m_fnOnDeviceFoundCallback();

		SetDeviceDefaultStates();
		g_oSystemManager.Pause( TFALSE );
		m_bFailed = TFALSE;
	}

	if ( TInputInterface* pInputInterface = TInputInterface::GetSingleton() )
	{
		pInputInterface->UnacquireAll();
		pInputInterface->FlushAll();
		pInputInterface->StopAllRepeats();
	}

	g_oSystemManager.Pause( TFALSE );
}

TDebugGLText* TRenderGLInterface::InitDebugText( TRenderGLInterface* a_pRenderer, TINT a_iBufferSize )
{
	if ( a_iBufferSize == 0 )
		a_iBufferSize = 5120;

	// The text buffer follows the object
	void* pMem = TMalloc( a_iBufferSize + 28 );

	if ( !pMem )
		return TNULL;

	TDebugGLText* pDebugText = new ( pMem ) TDebugGLText();
	pDebugText->m_pRenderer   = a_pRenderer;
	pDebugText->m_iBufferSize = a_iBufferSize;
	pDebugText->Reset();

	pDebugText->m_pFont = new TGLFont( "Arial", 10, TGLFont::GLFONT_BOLD );
	pDebugText->m_pFont->InitDeviceObjects( a_pRenderer );
	pDebugText->m_pFont->RestoreDeviceObjects();

	return pDebugText;
}

void TRenderGLInterface::SetDeviceDefaultStates()
{
	SetZEnable( TTRUE );

	// D3DCULL_CW
	SetCullMode( CULL_FRONT );

	SetTextureMinFilter( 0, TEXTUREFILTER_LINEAR );
	SetTextureMagFilter( 0, TEXTUREFILTER_LINEAR );
	SetTextureMipFilter( 0, TEXTUREFILTER_LINEAR );
	SetTextureAddress( 0, ADDRESSINGMODE_WRAP );
}

void TRenderGLInterface::SetTextureAddress( TINT a_iStage, ADDRESSINGMODE a_eAddressing, TEXCOORD a_eTextureCoordinate )
{
	TASSERT( a_iStage >= 0 && a_iStage < NUM_TEXTURE_STAGES );

	if ( a_eAddressing != ADDRESSINGMODE_WRAP && a_eAddressing != ADDRESSINGMODE_MIRROR &&
	     a_eAddressing != ADDRESSINGMODE_CLAMP && a_eAddressing != ADDRESSINGMODE_BORDER )
	{
		TERROR( "TRenderGLInterface::SetTextureAddress: Invalid addressing mode specified!\n" );
		return;
	}

	if ( a_eTextureCoordinate == TEXCOORD_U )
	{
		m_aAddressU[ a_iStage ] = a_eAddressing;
	}
	else if ( a_eTextureCoordinate == TEXCOORD_V )
	{
		m_aAddressV[ a_iStage ] = a_eAddressing;
	}
	else
	{
		TASSERT( a_eTextureCoordinate == TEXCOORD_UV );
		m_aAddressU[ a_iStage ] = a_eAddressing;
		m_aAddressV[ a_iStage ] = a_eAddressing;
	}

	m_uiDirtySamplers |= 1 << a_iStage;
}

TBOOL TRenderGLInterface::IsTextureFormatSupported( TTEXTURERESOURCEFORMAT a_eTextureFormat )
{
	switch ( a_eTextureFormat )
	{
		case TTEXTURERESOURCEFORMAT::R8G8B8A8:
		case TTEXTURERESOURCEFORMAT::R8G8B8:
		case TTEXTURERESOURCEFORMAT::R5G5B5A1:
		case TTEXTURERESOURCEFORMAT::DDS:
			return TTRUE;
		default:
			return TFALSE;
	}
}

TBOOL TRenderGLInterface::Supports32BitTextures()
{
	return TTRUE;
}

void TRenderGLInterface::OnInitializationFailureDisplay()
{
	TERROR( "Failed to create the display\n" );
#ifdef TOSHI_SKU_WINDOWS
	MessageBoxA( NULL, "Failed to create the display", "Initialization failure", 0 );
#endif
}

TBOOL TRenderGLInterface::Create( const TCHAR* a_szWindowName )
{
	TASSERT( TFALSE == IsCreated() );

	if ( TRenderInterface::Create() )
	{
		// The GL context lives on the window
		if ( !m_Window.Create( this, a_szWindowName ) || !m_Window.CreateContext() )
		{
			OnInitializationFailureDevice();
			return TFALSE;
		}

		BuildAdapterDatabase();
		CreateDeviceObjects();

		if ( m_bCreateSystemResources )
			CreateSystemResources();

		return TTRUE;
	}

	return TFALSE;
}

void TRenderGLInterface::RegisterOrderTable( TOrderTable* a_pOrderTable )
{
	m_OrderTables.Insert( a_pOrderTable );
}

#ifdef TOSHI_SKU_SWITCH

void TRenderGLInterface::SetSceneTargetSettings( TINT a_iScaleNum, TINT a_iScaleDen, TINT a_iSamples )
{
	const TBOOL bValid = a_iScaleNum > 0 && a_iScaleDen > 0 && a_iScaleNum <= a_iScaleDen && a_iScaleNum * 2 >= a_iScaleDen;
	m_iSceneScaleNum   = bValid ? a_iScaleNum : 1;
	m_iSceneScaleDen   = bValid ? a_iScaleDen : 1;
	m_iSceneSamples      = ( a_iSamples > 1 ) ? TMath::Min( a_iSamples, m_iMaxSamples ) : 0;
}

#endif // TOSHI_SKU_SWITCH

#pragma pack( push, 1 )
struct DDSPIXELFORMAT
{
	TUINT32 uiSize;
	TUINT32 uiFlags;
	TUINT32 uiFourCC;
	TUINT32 uiBitCount;
	TUINT32 uiRMask;
	TUINT32 uiGMask;
	TUINT32 uiBMask;
	TUINT32 uiAMask;
};

struct DDSHEADER
{
	TUINT32        uiMagic;
	TUINT32        uiSize;
	TUINT32        uiFlags;
	TUINT32        uiHeight;
	TUINT32        uiWidth;
	TUINT32        uiPitchOrLinearSize;
	TUINT32        uiDepth;
	TUINT32        uiMipMapCount;
	TUINT32        auiReserved1[ 11 ];
	DDSPIXELFORMAT oPixelFormat;
	TUINT32        auiCaps[ 4 ];
	TUINT32        uiReserved2;
};

struct TGAHEADER
{
	TUINT8  uiIDLength;
	TUINT8  uiColourMapType;
	TUINT8  uiImageType;
	TUINT8  auiColourMap[ 5 ];
	TUINT16 uiOriginX;
	TUINT16 uiOriginY;
	TUINT16 uiWidth;
	TUINT16 uiHeight;
	TUINT8  uiBitsPerPixel;
	TUINT8  uiDescriptor;
};
#pragma pack( pop )

static constexpr TUINT32 MakeFourCC( TCHAR a, TCHAR b, TCHAR c, TCHAR d )
{
	return TUINT32( TUINT8( a ) ) | ( TUINT32( TUINT8( b ) ) << 8 ) | ( TUINT32( TUINT8( c ) ) << 16 ) | ( TUINT32( TUINT8( d ) ) << 24 );
}

static TUINT8 ExpandMaskedChannel( TUINT32 a_uiPixel, TUINT32 a_uiMask )
{
	if ( a_uiMask == 0 )
		return 0xFF;

	TUINT32 uiShift = 0;
	while ( !( a_uiMask & ( 1u << uiShift ) ) ) uiShift++;

	const TUINT32 uiMax = a_uiMask >> uiShift;
	return TUINT8( ( ( ( a_uiPixel & a_uiMask ) >> uiShift ) * 255 + uiMax / 2 ) / uiMax );
}

static void DecodeColour565( TUINT16 a_uiColour, TUINT8* a_pOut )
{
	a_pOut[ 0 ] = TUINT8( ( ( a_uiColour >> 11 ) & 0x1F ) * 255 / 31 );
	a_pOut[ 1 ] = TUINT8( ( ( a_uiColour >> 5 ) & 0x3F ) * 255 / 63 );
	a_pOut[ 2 ] = TUINT8( ( a_uiColour & 0x1F ) * 255 / 31 );
	a_pOut[ 3 ] = 255;
}

// Decodes one DXT colour block to 16 RGBA pixels. Only DXT1 has the three colour mode
static void DecodeDXTColourBlock( const TUINT8* a_pBlock, TUINT8* a_pPixels, TBOOL a_bDXT1 )
{
	const TUINT16 uiColour0 = TUINT16( a_pBlock[ 0 ] | ( a_pBlock[ 1 ] << 8 ) );
	const TUINT16 uiColour1 = TUINT16( a_pBlock[ 2 ] | ( a_pBlock[ 3 ] << 8 ) );

	TUINT8 aColours[ 4 ][ 4 ];
	DecodeColour565( uiColour0, aColours[ 0 ] );
	DecodeColour565( uiColour1, aColours[ 1 ] );

	if ( !a_bDXT1 || uiColour0 > uiColour1 )
	{
		for ( TINT i = 0; i < 3; i++ )
		{
			aColours[ 2 ][ i ] = TUINT8( ( 2 * aColours[ 0 ][ i ] + aColours[ 1 ][ i ] ) / 3 );
			aColours[ 3 ][ i ] = TUINT8( ( aColours[ 0 ][ i ] + 2 * aColours[ 1 ][ i ] ) / 3 );
		}

		aColours[ 2 ][ 3 ] = 255;
		aColours[ 3 ][ 3 ] = 255;
	}
	else
	{
		for ( TINT i = 0; i < 3; i++ )
		{
			aColours[ 2 ][ i ] = TUINT8( ( aColours[ 0 ][ i ] + aColours[ 1 ][ i ] ) / 2 );
			aColours[ 3 ][ i ] = 0;
		}

		aColours[ 2 ][ 3 ] = 255;
		aColours[ 3 ][ 3 ] = 0;
	}

	for ( TINT i = 0; i < 16; i++ )
	{
		const TINT iIndex = ( a_pBlock[ 4 + i / 4 ] >> ( ( i % 4 ) * 2 ) ) & 3;
		TUtil::MemCopy( a_pPixels + i * 4, aColours[ iIndex ], 4 );
	}
}

// One mip level of DXT data to RGBA bytes
static void DecodeDXT( GLenum a_eFormat, const TUINT8* a_pData, TUINT32 a_uiWidth, TUINT32 a_uiHeight, TUINT8* a_pOut )
{
	const TBOOL bDXT1 = a_eFormat == GL_COMPRESSED_RGBA_S3TC_DXT1_EXT;

	for ( TUINT32 uiY = 0; uiY < a_uiHeight; uiY += 4 )
	{
		for ( TUINT32 uiX = 0; uiX < a_uiWidth; uiX += 4 )
		{
			TUINT8 aPixels[ 16 * 4 ];
			DecodeDXTColourBlock( bDXT1 ? a_pData : a_pData + 8, aPixels, bDXT1 );

			if ( a_eFormat == GL_COMPRESSED_RGBA_S3TC_DXT3_EXT )
			{
				for ( TINT i = 0; i < 16; i++ )
				{
					const TUINT8 uiAlpha = ( a_pData[ i / 2 ] >> ( ( i & 1 ) * 4 ) ) & 0xF;
					aPixels[ i * 4 + 3 ] = TUINT8( uiAlpha * 17 );
				}
			}
			else if ( a_eFormat == GL_COMPRESSED_RGBA_S3TC_DXT5_EXT )
			{
				TUINT8 aAlphas[ 8 ];
				aAlphas[ 0 ] = a_pData[ 0 ];
				aAlphas[ 1 ] = a_pData[ 1 ];

				if ( aAlphas[ 0 ] > aAlphas[ 1 ] )
				{
					for ( TINT i = 1; i < 7; i++ )
						aAlphas[ i + 1 ] = TUINT8( ( ( 7 - i ) * aAlphas[ 0 ] + i * aAlphas[ 1 ] ) / 7 );
				}
				else
				{
					for ( TINT i = 1; i < 5; i++ )
						aAlphas[ i + 1 ] = TUINT8( ( ( 5 - i ) * aAlphas[ 0 ] + i * aAlphas[ 1 ] ) / 5 );

					aAlphas[ 6 ] = 0;
					aAlphas[ 7 ] = 255;
				}

				for ( TINT i = 0; i < 16; i++ )
				{
					const TINT    iBit   = i * 3;
					const TUINT32 uiBits = a_pData[ 2 + iBit / 8 ] | ( TUINT32( iBit / 8 < 5 ? a_pData[ 3 + iBit / 8 ] : 0 ) << 8 );
					aPixels[ i * 4 + 3 ] = aAlphas[ ( uiBits >> ( iBit % 8 ) ) & 7 ];
				}
			}

			const TUINT32 uiBlockWidth  = TMath::Min( a_uiWidth - uiX, 4u );
			const TUINT32 uiBlockHeight = TMath::Min( a_uiHeight - uiY, 4u );

			for ( TUINT32 uiRow = 0; uiRow < uiBlockHeight; uiRow++ )
				TUtil::MemCopy( a_pOut + ( ( uiY + uiRow ) * a_uiWidth + uiX ) * 4, aPixels + uiRow * 4 * 4, uiBlockWidth * 4 );

			a_pData += bDXT1 ? 8 : 16;
		}
	}
}

static TUINT8* DecodeTGA( const void* a_pData, TUINT32 a_uiDataSize, TUINT32& a_rWidth, TUINT32& a_rHeight, TBOOL* a_pHasAlpha )
{
	if ( a_uiDataSize < sizeof( TGAHEADER ) )
		return TNULL;

	const TGAHEADER& rHeader = *TSTATICCAST( const TGAHEADER, a_pData );
	const TUINT8*    pData   = TSTATICCAST( const TUINT8, a_pData ) + sizeof( TGAHEADER ) + rHeader.uiIDLength;
	const TUINT8*    pEnd    = TSTATICCAST( const TUINT8, a_pData ) + a_uiDataSize;

	const TUINT32 uiWidth     = rHeader.uiWidth;
	const TUINT32 uiHeight    = rHeader.uiHeight;
	const TUINT32 uiPixelSize = rHeader.uiBitsPerPixel / 8;
	const TBOOL   bRLE        = rHeader.uiImageType == 10 || rHeader.uiImageType == 11;
	const TBOOL   bGrey       = rHeader.uiImageType == 3 || rHeader.uiImageType == 11;
	const TBOOL   bTrueColour = rHeader.uiImageType == 2 || rHeader.uiImageType == 10;

	if ( ( !bGrey && !bTrueColour ) || uiPixelSize == 0 || uiPixelSize > 4 || uiWidth == 0 || uiHeight == 0 )
	{
		TERROR( "Unsupported TGA image type %d (%d bpp)\n", rHeader.uiImageType, rHeader.uiBitsPerPixel );
		return TNULL;
	}

	const TBOOL bBottomUp = ( rHeader.uiDescriptor & 0x20 ) == 0;
	TUINT8*     pPixels   = TSTATICCAST( TUINT8, TMalloc( uiWidth * uiHeight * 4 ) );
	TBOOL       bHasAlpha = TFALSE;

	TUINT32 uiRunLeft = 0;
	TBOOL   bRawRun   = TFALSE;
	TUINT8  aPixel[ 4 ] = { 0, 0, 0, 255 };

	for ( TUINT32 uiIndex = 0; uiIndex < uiWidth * uiHeight; uiIndex++ )
	{
		if ( bRLE && uiRunLeft == 0 )
		{
			if ( pData >= pEnd ) break;

			const TUINT8 uiPacket = *pData++;
			uiRunLeft             = ( uiPacket & 0x7F ) + 1;
			bRawRun               = !( uiPacket & 0x80 );

			if ( !bRawRun )
			{
				if ( pData + uiPixelSize > pEnd ) break;
				TUtil::MemCopy( aPixel, pData, uiPixelSize );
				pData += uiPixelSize;
			}
		}

		if ( !bRLE || bRawRun )
		{
			if ( pData + uiPixelSize > pEnd ) break;
			TUtil::MemCopy( aPixel, pData, uiPixelSize );
			pData += uiPixelSize;
		}

		if ( bRLE ) uiRunLeft--;

		const TUINT32 uiRow = uiIndex / uiWidth;
		const TUINT32 uiCol = uiIndex % uiWidth;
		TUINT8*       pOut  = pPixels + ( ( bBottomUp ? uiHeight - 1 - uiRow : uiRow ) * uiWidth + uiCol ) * 4;

		if ( bGrey )
		{
			pOut[ 0 ] = pOut[ 1 ] = pOut[ 2 ] = aPixel[ 0 ];
			pOut[ 3 ]                         = 255;
		}
		else if ( uiPixelSize == 2 )
		{
			const TUINT16 uiValue = TUINT16( aPixel[ 0 ] | ( aPixel[ 1 ] << 8 ) );
			pOut[ 0 ]             = TUINT8( ( ( uiValue >> 10 ) & 0x1F ) * 255 / 31 );
			pOut[ 1 ]             = TUINT8( ( ( uiValue >> 5 ) & 0x1F ) * 255 / 31 );
			pOut[ 2 ]             = TUINT8( ( uiValue & 0x1F ) * 255 / 31 );
			pOut[ 3 ]             = 255;
		}
		else
		{
			pOut[ 0 ] = aPixel[ 2 ];
			pOut[ 1 ] = aPixel[ 1 ];
			pOut[ 2 ] = aPixel[ 0 ];
			pOut[ 3 ] = uiPixelSize == 4 ? aPixel[ 3 ] : 255;
			bHasAlpha |= uiPixelSize == 4;
		}
	}

	a_rWidth  = uiWidth;
	a_rHeight = uiHeight;

	if ( a_pHasAlpha )
		*a_pHasAlpha = bHasAlpha;

	return pPixels;
}

TUINT8* TRenderGLInterface::DecodeImage( const void* a_pData, TUINT32 a_uiDataSize, TUINT32& a_rWidth, TUINT32& a_rHeight )
{
	if ( a_uiDataSize >= sizeof( DDSHEADER ) && TUtil::MemCompare( a_pData, "DDS ", 4 ) == 0 )
	{
		const DDSHEADER& rHeader = *TSTATICCAST( const DDSHEADER, a_pData );
		const TUINT8*    pData   = TSTATICCAST( const TUINT8, a_pData ) + sizeof( DDSHEADER );

		a_rWidth  = rHeader.uiWidth;
		a_rHeight = rHeader.uiHeight;

		TUINT8* pPixels = TSTATICCAST( TUINT8, TMalloc( a_rWidth * a_rHeight * 4 ) );

		switch ( rHeader.oPixelFormat.uiFourCC )
		{
			case MakeFourCC( 'D', 'X', 'T', '1' ): DecodeDXT( GL_COMPRESSED_RGBA_S3TC_DXT1_EXT, pData, a_rWidth, a_rHeight, pPixels ); return pPixels;
			case MakeFourCC( 'D', 'X', 'T', '3' ): DecodeDXT( GL_COMPRESSED_RGBA_S3TC_DXT3_EXT, pData, a_rWidth, a_rHeight, pPixels ); return pPixels;
			case MakeFourCC( 'D', 'X', 'T', '5' ): DecodeDXT( GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, pData, a_rWidth, a_rHeight, pPixels ); return pPixels;
		}

		const TUINT32 uiPixelSize = rHeader.oPixelFormat.uiBitCount / 8;

		for ( TUINT32 i = 0; i < a_rWidth * a_rHeight; i++ )
		{
			TUINT32 uiValue = 0;

			for ( TUINT32 uiByte = 0; uiByte < uiPixelSize; uiByte++ )
				uiValue |= TUINT32( pData[ i * uiPixelSize + uiByte ] ) << ( uiByte * 8 );

			pPixels[ i * 4 + 0 ] = ExpandMaskedChannel( uiValue, rHeader.oPixelFormat.uiRMask );
			pPixels[ i * 4 + 1 ] = ExpandMaskedChannel( uiValue, rHeader.oPixelFormat.uiGMask );
			pPixels[ i * 4 + 2 ] = ExpandMaskedChannel( uiValue, rHeader.oPixelFormat.uiBMask );
			pPixels[ i * 4 + 3 ] = ExpandMaskedChannel( uiValue, rHeader.oPixelFormat.uiAMask );
		}

		return pPixels;
	}

	return DecodeTGA( a_pData, a_uiDataSize, a_rWidth, a_rHeight, TNULL );
}

TBOOL TRenderGLInterface::AddStripToBatch( const TUINT16* a_pIndices, TUINT a_uiIndexCount, GLuint a_uiVertexBuffer, TUINT a_uiStride, TUINT a_uiVertexOffset )
{
	// Up to 3 indices join it to the previous strip
	if ( !a_pIndices || a_uiIndexCount == 0 || a_uiIndexCount + 3 > STRIP_BATCH_MAX_INDICES )
		return TFALSE;

	if ( m_uiStripBatchCount != 0 && ( a_uiVertexBuffer != m_uiStripBatchVertexBuffer || a_uiStride != m_uiStripBatchStride || m_uiStripBatchCount + a_uiIndexCount + 3 > STRIP_BATCH_MAX_INDICES ) )
		FlushStripBatch();

	m_uiStripBatchVertexBuffer = a_uiVertexBuffer;
	m_uiStripBatchStride       = a_uiStride;

	const TUINT32 uiBaseVertex = a_uiVertexOffset / a_uiStride;
	TUINT32*      pOut         = m_pStripBatchIndices + m_uiStripBatchCount;

	if ( m_uiStripBatchCount != 0 )
	{
		// Degenerate triangles, the new strip has to start on an even index to keep its winding
		const TUINT32 uiFirst = a_pIndices[ 0 ] + uiBaseVertex;

		*pOut = pOut[ -1 ];
		pOut++;
		*pOut++ = uiFirst;

		if ( ( m_uiStripBatchCount + 2 ) & 1 )
			*pOut++ = uiFirst;
	}

	for ( TUINT i = 0; i < a_uiIndexCount; i++ )
		*pOut++ = a_pIndices[ i ] + uiBaseVertex;

	m_uiStripBatchCount = TUINT32( pOut - m_pStripBatchIndices );
	return TTRUE;
}

void TRenderGLInterface::SetVec4InVSBuffer( TINT a_iIndex, const void* a_pSrc, TINT a_iCount )
{
	const TUINT32 uiOffset = a_iIndex * sizeof( TVector4 );
	const TUINT32 uiSize   = a_iCount * sizeof( TVector4 );
	TASSERT( uiOffset + uiSize <= CONSTANT_BUFFER_SIZE );

	TUINT8* pDst = m_pConstantBufferData + uiOffset;

	if ( m_bConstantBufferChanged || TUtil::MemCompare( pDst, a_pSrc, uiSize ) != 0 )
	{
		TUtil::MemCopy( pDst, a_pSrc, uiSize );
		m_bConstantBufferChanged = TTRUE;
	}
}

void TRenderGLInterface::GetViewport( TINT& a_rX, TINT& a_rY, TINT& a_rWidth, TINT& a_rHeight ) const
{
	a_rX      = m_aViewport[ 0 ];
	a_rY      = m_aViewport[ 1 ];
	a_rWidth  = m_aViewport[ 2 ];
	a_rHeight = m_aViewport[ 3 ];
}

void TRenderGLInterface::SetVertexBuffer( TUINT a_uiStream, GLuint a_uiVertexBuffer, TUINT a_uiStride, TUINT a_uiOffset )
{
	TASSERT( a_uiStream < MAX_VERTEX_STREAMS );

	m_auiCurrentVertexBuffers[ a_uiStream ] = a_uiVertexBuffer;
	m_auiCurrentStrides[ a_uiStream ]       = a_uiStride;
	m_auiCurrentOffsets[ a_uiStream ]       = a_uiOffset;
}

void TRenderGLInterface::SetIndexBuffer( GLuint a_uiIndexBuffer, GLenum a_eFormat, TUINT a_uiOffset )
{
	m_uiCurrentIndexBuffer = a_uiIndexBuffer;
	m_eCurrentIndexFormat  = a_eFormat;
	m_uiCurrentIndexOffset = a_uiOffset;
}

void TRenderGLInterface::InvalidateStateCache()
{
	m_bStateCacheValid = TFALSE;
}

void TRenderGLInterface::ResetStateCache()
{
	m_uiDirtySamplers = ( 1u << NUM_TEXTURE_STAGES ) - 1;

	InvalidateStateCache();

	m_uiImmediateVertexCurrentOffset = 0;
	m_uiImmediateIndexCurrentOffset  = 0;
}

// The alpha channel blends the same way unless SetDstAlpha replaces it
static TBOOL IsDstAlpha( const TRenderGLInterface::BLENDSTATE& a_rState )
{
	return a_rState.SrcBlendAlpha == GL_CONSTANT_ALPHA;
}

// Alpha blend factors can't use the colour ones
static GLenum GetAlphaBlend( GLenum a_eBlend )
{
	switch ( a_eBlend )
	{
		case GL_SRC_COLOR: return GL_SRC_ALPHA;
		case GL_ONE_MINUS_SRC_COLOR: return GL_ONE_MINUS_SRC_ALPHA;
		case GL_DST_COLOR: return GL_DST_ALPHA;
		case GL_ONE_MINUS_DST_COLOR: return GL_ONE_MINUS_DST_ALPHA;
		default: return a_eBlend;
	}
}

void TRenderGLInterface::SetSrcBlend( GLenum a_eBlend )
{
	m_oCurrentBlend.SrcBlend = a_eBlend;

	if ( !IsDstAlpha( m_oCurrentBlend ) )
		m_oCurrentBlend.SrcBlendAlpha = GetAlphaBlend( a_eBlend );
}

void TRenderGLInterface::SetDestBlend( GLenum a_eBlend )
{
	m_oCurrentBlend.DestBlend = a_eBlend;

	if ( !IsDstAlpha( m_oCurrentBlend ) )
		m_oCurrentBlend.DestBlendAlpha = GetAlphaBlend( a_eBlend );
}

void TRenderGLInterface::SetBlendOp( GLenum a_eBlendOp )
{
	m_oCurrentBlend.BlendOp = a_eBlendOp;

	if ( !IsDstAlpha( m_oCurrentBlend ) )
		m_oCurrentBlend.BlendOpAlpha = a_eBlendOp;
}

TVector4 TRenderGLInterface::GetAlphaTestParams() const
{
	// x: where the alpha passes (AlphaTest in the shader prelude), the GL function less GL_NEVER (0 never ... 7 always);
	// 7 with the test off, 0 for a function that isn't one (the shader discards everything, as GL's would fail)
	const TUINT32 uiMask = m_eAlphaFunc - GL_NEVER;
	const TFLOAT  fMask  = !m_bAlphaTestEnable ? 7.0f : ( uiMask <= 7 ? TFLOAT( uiMask ) : 0.0f );
	return TVector4( fMask, m_uiAlphaRef / 255.0f, 0.0f, 0.0f );
}

void TRenderGLInterface::GetFogParams( TVector4& a_rParams, TVector4& a_rColour ) const
{
	a_rParams = TVector4( m_bFogEnable ? 1.0f : 0.0f, m_fFogStart, m_fFogEnd, 0.0f );
	a_rColour = TVector4( ( ( m_uiFogColour >> 16 ) & 0xFF ) / 255.0f, ( ( m_uiFogColour >> 8 ) & 0xFF ) / 255.0f, ( m_uiFogColour & 0xFF ) / 255.0f, 1.0f );
}

void TRenderGLInterface::SetTransform( TRANSFORM a_eTransform, const TMatrix44& a_rMatrix )
{
	m_aTransforms[ a_eTransform ] = a_rMatrix;
}

void TRenderGLInterface::SetTexture( TUINT a_uiStage, GLuint a_uiTexture )
{
	TASSERT( a_uiStage < NUM_TEXTURE_STAGES );

	m_auiCurrentTextures[ a_uiStage ] = a_uiTexture;
}

void TRenderGLInterface::SetTextureMinFilter( TUINT a_uiStage, TEXTUREFILTER a_eFilter )
{
	TASSERT( a_uiStage < NUM_TEXTURE_STAGES );

	m_aMinFilters[ a_uiStage ] = a_eFilter;
	m_uiDirtySamplers |= 1 << a_uiStage;
}

void TRenderGLInterface::SetTextureMagFilter( TUINT a_uiStage, TEXTUREFILTER a_eFilter )
{
	TASSERT( a_uiStage < NUM_TEXTURE_STAGES );

	m_aMagFilters[ a_uiStage ] = a_eFilter;
	m_uiDirtySamplers |= 1 << a_uiStage;
}

void TRenderGLInterface::SetTextureMipFilter( TUINT a_uiStage, TEXTUREFILTER a_eFilter )
{
	TASSERT( a_uiStage < NUM_TEXTURE_STAGES );

	m_aMipFilters[ a_uiStage ] = a_eFilter;
	m_uiDirtySamplers |= 1 << a_uiStage;
}

void TRenderGLInterface::CaptureStateBlock( STATEBLOCK& a_rStateBlock ) const
{
	a_rStateBlock.oDepth           = m_oCurrentDepth;
	a_rStateBlock.oRasterizer      = m_oCurrentRasterizer;
	a_rStateBlock.oBlend           = m_oCurrentBlend;
	a_rStateBlock.bAlphaTestEnable = m_bAlphaTestEnable;
	a_rStateBlock.eAlphaFunc       = m_eAlphaFunc;
	a_rStateBlock.uiAlphaRef       = m_uiAlphaRef;
	a_rStateBlock.bFogEnable       = m_bFogEnable;
	a_rStateBlock.eTextureOp       = m_eTextureOp;
	a_rStateBlock.uiTexture        = m_auiCurrentTextures[ 0 ];
	a_rStateBlock.eMinFilter       = m_aMinFilters[ 0 ];
	a_rStateBlock.eMagFilter       = m_aMagFilters[ 0 ];
	a_rStateBlock.eMipFilter       = m_aMipFilters[ 0 ];
}

void TRenderGLInterface::ApplyStateBlock( const STATEBLOCK& a_rStateBlock )
{
	m_oCurrentDepth      = a_rStateBlock.oDepth;
	m_oCurrentRasterizer = a_rStateBlock.oRasterizer;
	m_oCurrentBlend      = a_rStateBlock.oBlend;
	m_bAlphaTestEnable   = a_rStateBlock.bAlphaTestEnable;
	m_eAlphaFunc         = a_rStateBlock.eAlphaFunc;
	m_uiAlphaRef         = a_rStateBlock.uiAlphaRef;
	m_bFogEnable         = a_rStateBlock.bFogEnable;
	m_eTextureOp         = a_rStateBlock.eTextureOp;

	SetTexture( 0, a_rStateBlock.uiTexture );
	SetTextureMinFilter( 0, a_rStateBlock.eMinFilter );
	SetTextureMagFilter( 0, a_rStateBlock.eMagFilter );
	SetTextureMipFilter( 0, a_rStateBlock.eMipFilter );
}

void TRenderGLInterface::UpdateSamplerStates()
{
	for ( TUINT32 i = 0; m_uiDirtySamplers != 0; i++ )
	{
		if ( !( m_uiDirtySamplers & ( 1 << i ) ) )
			continue;

		m_uiDirtySamplers &= ~( 1 << i );

		m_auiCurrentSamplers[ i ] = GetSamplerState( m_aMinFilters[ i ], m_aMagFilters[ i ], m_aMipFilters[ i ], m_aAddressU[ i ], m_aAddressV[ i ] );
	}
}

void TRenderGLInterface::UpdateFixedFunctionConstants()
{
	TMatrix44 oWorldView;
	oWorldView.Multiply( m_aTransforms[ TRANSFORM_VIEW ], m_aTransforms[ TRANSFORM_WORLD ] );

	TMatrix44 oWorldViewProjection;
	oWorldViewProjection.Multiply( m_aTransforms[ TRANSFORM_PROJECTION ], oWorldView );

	TVector4 vParams = GetAlphaTestParams();
	vParams.w        = ( m_eTextureOp == TEXTUREOP_MODULATE && m_auiCurrentTextures[ 0 ] ) ? 1.0f : 0.0f;

	SetVec4InVSBuffer( 0, &oWorldViewProjection, 4 );
	SetVec4InVSBuffer( 4, &vParams );
}

void TRenderGLInterface::SetStencil( TBOOL a_bEnable, GLenum a_eFunc, TUINT a_uiStencilRef, TUINT8 a_uiMask, GLenum a_eFailOp, GLenum a_eDepthFailOp, GLenum a_ePassOp )
{
	m_oCurrentDepth.bStencilEnable     = a_bEnable;
	m_oCurrentDepth.StencilMask        = a_uiMask;
	m_oCurrentDepth.StencilFunc        = a_eFunc;
	m_oCurrentDepth.StencilFailOp      = a_eFailOp;
	m_oCurrentDepth.StencilDepthFailOp = a_eDepthFailOp;
	m_oCurrentDepth.StencilPassOp      = a_ePassOp;
	m_oCurrentDepth.uiStencilRef       = a_uiStencilRef;
}

void TRenderGLInterface::SetDepthBias( TINT a_iDepthBias, TFLOAT a_fSlopeScaledDepthBias )
{
	m_oCurrentRasterizer.iDepthBias            = a_iDepthBias;
	m_oCurrentRasterizer.fSlopeScaledDepthBias = a_fSlopeScaledDepthBias;
}

void TRenderGLInterface::SetDstAlpha( TFLOAT a_fAlpha )
{
	if ( a_fAlpha >= 0.0f )
	{
		m_oCurrentBlend.fBlendFactorAlpha = a_fAlpha;
		m_oCurrentBlend.BlendOpAlpha      = GL_FUNC_ADD;
		m_oCurrentBlend.SrcBlendAlpha     = GL_CONSTANT_ALPHA;
		m_oCurrentBlend.DestBlendAlpha    = GL_ZERO;
	}
	else
	{
		m_oCurrentBlend.BlendOpAlpha   = m_oCurrentBlend.BlendOp;
		m_oCurrentBlend.SrcBlendAlpha  = GetAlphaBlend( m_oCurrentBlend.SrcBlend );
		m_oCurrentBlend.DestBlendAlpha = GetAlphaBlend( m_oCurrentBlend.DestBlend );
	}
}

//=============================================================================
// Barnyard-NX: the deko3d back end of TRenderGLInterface
//
// The engine and the game draw through the same interface as the GL renderer (D3D8-style states, GL enums and
// GLuint handles); this part puts it on deko3d directly instead of Mesa. The shaders are the GL renderer's GLSL,
// compiled ahead of time to DKSH by nx/tools/dk_shaders.py, so lighting, fog, skinning and the alpha test are the
// same code. Patterns from WOTW-NX's deko3d renderer (memory pools, per-frame ring, tile size fix, uploads) and
// notes from Plume's deko3d back end (MIT) on clears, MSAA and ZCull.
//
// - Device in GL conventions (depth -1..1, lower left origin): the viewport, scissor and shader maths of the GL
//   renderer apply unchanged; the swapchain tells the compositor to flip the image.
// - Two frames in flight. Constants, immediate vertices and indices, staging data and the command memory come from a
//   ring of CPU-written memory per frame, reused once that frame's fence has signalled.
// - Vertex and index buffers live in CPU-visible GPU memory; an update of a range the GPU may still read moves the
//   buffer to new memory (renaming) instead of waiting.
// - Textures, render targets and their depth live in image memory with hardware compression on render targets.
// - States are only sent when they change; a program without the alpha test (and its discard, which keeps the GPU
//   from rejecting hidden pixels before shading) is used whenever the alpha test is off.
//=============================================================================

static constexpr TUINT32 DK_FRAMES             = 2;
static constexpr TUINT32 DK_SWAP_IMAGES        = 3;
static constexpr TUINT32 DK_RING_CHUNK         = 16u << 20;
static constexpr TUINT32 DK_CMD_GRAIN          = 0x10000;
static constexpr TUINT32 DK_MAX_IMAGES         = 8192;
static constexpr TUINT32 DK_NUM_SAMPLERS       = 3 * 3 * 3 * ADDRESSINGMODE_NUMOF * ADDRESSINGMODE_NUMOF;
static constexpr TUINT32 DK_IMAGE_HEAP_SIZE    = 64u << 20;
static constexpr TUINT32 DK_BUFFER_HEAP_SIZE   = 32u << 20;
static constexpr TUINT32 DK_DRAIN_RING_BYTES   = 96u << 20; // loading: let the GPU catch up instead of growing further
static constexpr GLuint  DK_RING_VERTEX_BUFFER = 0xFFFFFFF0u;
static constexpr GLuint  DK_RING_INDEX_BUFFER  = 0xFFFFFFF1u;

static TUINT32 DKAlignUp( TUINT32 a_uiValue, TUINT32 a_uiAlign ) { return ( a_uiValue + a_uiAlign - 1 ) & ~( a_uiAlign - 1 ); }

// See WOTW-NX dk_tiles.h: the level 0 block height that the copy engine and the texture unit agree on for an image
// a_uiRows rows (of texels, or of blocks for compressed formats) high. Without it 6 to 8 row images were written
// with 2 GOB blocks and read with 1 GOB blocks.
static TUINT32 DKLevel0TileH( TUINT32 a_uiRows )
{
	const TUINT32 uiGobs = ( a_uiRows + a_uiRows / 2 + 7 ) / 8;
	TUINT32       uiTile = uiGobs >= 16 ? 4u : uiGobs >= 8 ? 3u : uiGobs >= 4 ? 2u : uiGobs >= 2 ? 1u : 0u;

	while ( uiTile && ( 8u << ( uiTile - 1 ) ) >= a_uiRows )
		uiTile--;

	return uiTile;
}

// First-fit allocator over one memory block
class DKPool
{
public:
	void Reset( TUINT32 a_uiSize )
	{
		m_uiSize = a_uiSize;
		m_uiUsed = 0;
		m_aFree.clear();
		m_aFree.push_back( { 0, a_uiSize } );
	}

	TBOOL Alloc( TUINT32 a_uiBytes, TUINT32 a_uiAlign, TUINT32& a_ruiOffset )
	{
		a_uiBytes = DKAlignUp( a_uiBytes, 0x100 );
		a_uiAlign = TMath::Max( a_uiAlign, 0x100u );

		for ( size_t i = 0; i < m_aFree.size(); i++ )
		{
			const SPAN    oSpan = m_aFree[ i ];
			const TUINT64 uiAt  = ( TUINT64( oSpan.uiOffset ) + a_uiAlign - 1 ) & ~TUINT64( a_uiAlign - 1 );

			if ( uiAt + a_uiBytes > TUINT64( oSpan.uiOffset ) + oSpan.uiSize )
				continue;

			const TUINT32 uiEnd     = TUINT32( uiAt ) + a_uiBytes;
			const TUINT32 uiSpanEnd = oSpan.uiOffset + oSpan.uiSize;
			m_aFree.erase( m_aFree.begin() + i );

			if ( uiEnd < uiSpanEnd ) m_aFree.insert( m_aFree.begin() + i, { uiEnd, uiSpanEnd - uiEnd } );
			if ( uiAt > oSpan.uiOffset ) m_aFree.insert( m_aFree.begin() + i, { oSpan.uiOffset, TUINT32( uiAt ) - oSpan.uiOffset } );

			m_uiUsed += a_uiBytes;
			a_ruiOffset = TUINT32( uiAt );
			return TTRUE;
		}

		return TFALSE;
	}

	void Free( TUINT32 a_uiOffset, TUINT32 a_uiBytes )
	{
		a_uiBytes = DKAlignUp( a_uiBytes, 0x100 );
		size_t i  = 0;

		while ( i < m_aFree.size() && m_aFree[ i ].uiOffset < a_uiOffset ) i++;

		m_aFree.insert( m_aFree.begin() + i, { a_uiOffset, a_uiBytes } );
		m_uiUsed -= a_uiBytes;

		if ( i + 1 < m_aFree.size() && m_aFree[ i ].uiOffset + m_aFree[ i ].uiSize == m_aFree[ i + 1 ].uiOffset )
		{
			m_aFree[ i ].uiSize += m_aFree[ i + 1 ].uiSize;
			m_aFree.erase( m_aFree.begin() + i + 1 );
		}

		if ( i > 0 && m_aFree[ i - 1 ].uiOffset + m_aFree[ i - 1 ].uiSize == m_aFree[ i ].uiOffset )
		{
			m_aFree[ i - 1 ].uiSize += m_aFree[ i ].uiSize;
			m_aFree.erase( m_aFree.begin() + i );
		}
	}

	TUINT32 GetUsed() const { return m_uiUsed; }
	TUINT32 GetSize() const { return m_uiSize; }

private:
	struct SPAN
	{
		TUINT32 uiOffset;
		TUINT32 uiSize;
	};

	std::vector<SPAN> m_aFree;
	TUINT32           m_uiSize = 0;
	TUINT32           m_uiUsed = 0;
};

struct DKALLOC
{
	TINT32  iHeap    = -1;
	TUINT32 uiOffset = 0;
	TUINT32 uiSize   = 0;
};

// Memory blocks of one kind, a new one when the others are full; an allocation bigger than a block gets its own
class DKHeapSet
{
public:
	void Init( DkDevice a_hDevice, TUINT32 a_uiFlags, TUINT32 a_uiBlockSize, const TCHAR* a_szName )
	{
		m_hDevice     = a_hDevice;
		m_uiFlags     = a_uiFlags;
		m_uiBlockSize = a_uiBlockSize;
		m_szName      = a_szName;
	}

	TBOOL Alloc( TUINT32 a_uiSize, TUINT32 a_uiAlign, DKALLOC& a_rAlloc )
	{
		for ( size_t i = 0; i < m_aHeaps.size(); i++ )
		{
			if ( m_aHeaps[ i ].hMem && m_aHeaps[ i ].oPool.Alloc( a_uiSize, a_uiAlign, a_rAlloc.uiOffset ) )
			{
				a_rAlloc.iHeap  = TINT32( i );
				a_rAlloc.uiSize = a_uiSize;
				return TTRUE;
			}
		}

		const TUINT32   uiBlockSize = TMath::Max( m_uiBlockSize, DKAlignUp( a_uiSize + a_uiAlign, DK_MEMBLOCK_ALIGNMENT ) );
		DkMemBlockMaker oMaker;
		dkMemBlockMakerDefaults( &oMaker, m_hDevice, uiBlockSize );
		oMaker.flags = m_uiFlags;

		HEAP oHeap;
		oHeap.hMem = dkMemBlockCreate( &oMaker );

		if ( !oHeap.hMem )
		{
			TERROR( "deko3d: out of %s memory (%u bytes asked, %llu in use)\n", m_szName, a_uiSize, (unsigned long long)GetUsed() );
			return TFALSE;
		}

		oHeap.pCpu  = TSTATICCAST( TUINT8, dkMemBlockGetCpuAddr( oHeap.hMem ) );
		oHeap.uiGpu = dkMemBlockGetGpuAddr( oHeap.hMem );
		oHeap.oPool.Reset( uiBlockSize );

		size_t uiIndex = 0;
		while ( uiIndex < m_aHeaps.size() && m_aHeaps[ uiIndex ].hMem ) uiIndex++;

		if ( uiIndex == m_aHeaps.size() )
			m_aHeaps.push_back( oHeap );
		else
			m_aHeaps[ uiIndex ] = oHeap;

		m_uiReserved += uiBlockSize;
		TINFO( "deko3d: %s heap %d, %u MiB (%llu MiB reserved)\n", m_szName, TINT( uiIndex ), uiBlockSize >> 20, (unsigned long long)( m_uiReserved >> 20 ) );

		HEAP& rHeap = m_aHeaps[ uiIndex ];
		rHeap.oPool.Alloc( a_uiSize, a_uiAlign, a_rAlloc.uiOffset );
		a_rAlloc.iHeap  = TINT32( uiIndex );
		a_rAlloc.uiSize = a_uiSize;
		return TTRUE;
	}

	void Free( DKALLOC& a_rAlloc )
	{
		if ( a_rAlloc.iHeap < 0 ) return;

		HEAP& rHeap = m_aHeaps[ a_rAlloc.iHeap ];
		rHeap.oPool.Free( a_rAlloc.uiOffset, a_rAlloc.uiSize );

		// Blocks beyond the first come back to the system once empty (a level's textures are freed together)
		if ( a_rAlloc.iHeap != 0 && rHeap.oPool.GetUsed() == 0 )
		{
			m_uiReserved -= rHeap.oPool.GetSize();
			dkMemBlockDestroy( rHeap.hMem );
			rHeap = HEAP();
		}

		a_rAlloc = DKALLOC();
	}

	void Destroy()
	{
		for ( HEAP& rHeap : m_aHeaps )
			if ( rHeap.hMem ) dkMemBlockDestroy( rHeap.hMem );

		m_aHeaps.clear();
		m_uiReserved = 0;
	}

	DkMemBlock GetMem( const DKALLOC& a_rAlloc ) const { return m_aHeaps[ a_rAlloc.iHeap ].hMem; }
	TUINT8*    GetCpu( const DKALLOC& a_rAlloc ) const { return m_aHeaps[ a_rAlloc.iHeap ].pCpu + a_rAlloc.uiOffset; }
	DkGpuAddr  GetGpu( const DKALLOC& a_rAlloc ) const { return m_aHeaps[ a_rAlloc.iHeap ].uiGpu + a_rAlloc.uiOffset; }

	TUINT64 GetUsed() const
	{
		TUINT64 uiUsed = 0;
		for ( const HEAP& rHeap : m_aHeaps )
			if ( rHeap.hMem ) uiUsed += rHeap.oPool.GetUsed();
		return uiUsed;
	}

	TUINT64 GetReserved() const { return m_uiReserved; }

private:
	struct HEAP
	{
		DkMemBlock hMem  = TNULL;
		TUINT8*    pCpu  = TNULL;
		DkGpuAddr  uiGpu = 0;
		DKPool     oPool;
	};

	std::vector<HEAP> m_aHeaps;
	DkDevice          m_hDevice     = TNULL;
	TUINT32           m_uiFlags     = 0;
	TUINT32           m_uiBlockSize = 0;
	TUINT64           m_uiReserved  = 0;
	const TCHAR*      m_szName      = "";
};

// The MSAA resolve at full size (deko3d.ini shaderresolve=1): a fullscreen triangle that averages the samples of each
// pixel of the scene into the back buffer, as the 2D engine's resolve does. Compiled by nx/tools/dk_shaders.py
static const TCHAR s_szResolveShader[] = R"(
#ifdef VERTEX_SHADER

void main()
{
	vec2 vCorner = vec2( float( ( gl_VertexID << 1 ) & 2 ), float( gl_VertexID & 2 ) );
	gl_Position  = vec4( vCorner * 2.0 - 1.0, 0.0, 1.0 );
}

#else

layout( binding = 0 ) uniform sampler2DMS g_tScene;

void main()
{
	ivec2 vPixel   = ivec2( gl_FragCoord.xy );
	int   iSamples = textureSamples( g_tScene );
	vec4  vSum     = vec4( 0.0 );

	for ( int i = 0; i < iSamples; i++ )
		vSum += texelFetch( g_tScene, vPixel, i );

	o_vColour = vSum / float( iSamples );
}

#endif
)";

struct DKSHADERBLOB
{
	const TCHAR*         szProgram;
	TUINT64              uiHash;
	const TCHAR*         szDefines;
	TUINT32              uiBlockSize;
	const unsigned char* pVertex;
	TUINT32              uiVertexSize;
	const unsigned char* pFragment;
	TUINT32              uiFragmentSize;
};

#include "dk_shaders.inc"

static constexpr TUINT32 DK_NUM_SHADER_BLOBS = sizeof( s_aDkShaders ) / sizeof( s_aDkShaders[ 0 ] );

struct DKTEXTURE
{
	TBOOL         bUsed     = TFALSE;
	TBOOL         bExternal = TFALSE; // a render target's image, owned by the renderer
	DkImage       oImage;
	DKALLOC       oAlloc;
	TUINT32       uiWidth  = 0;
	TUINT32       uiHeight = 0;
	TUINT32       uiLevels = 0;
	DkImageFormat eFormat  = DkImageFormat_RGBA8_Unorm;
	TUINT64       uiLastUse = 0;
};

struct DKBUFFER
{
	TBOOL     bUsed     = TFALSE;
	DKALLOC   oAlloc;
	TUINT32   uiSize    = 0;
	TUINT64   uiLastUse = 0;
	TUINT32   uiWrittenLo = 0; // the range written since the memory was given to the buffer
	TUINT32   uiWrittenHi = 0;
};

struct DKPROGRAM
{
	TBOOL   bUsed       = TFALSE;
	TUINT32 uiBlob      = 0;
	GLuint  uiNoAlphaTest = 0;
};

struct DKRINGCHUNK
{
	DkMemBlock hMem  = TNULL;
	TUINT8*    pCpu  = TNULL;
	DkGpuAddr  uiGpu = 0;
	TUINT32    uiSize = 0;
};

struct DKFRAME
{
	std::vector<DKRINGCHUNK> aChunks;
	TUINT32                  uiChunk   = 0;
	TUINT32                  uiOffset  = 0;
	TUINT64                  uiUsed    = 0;
	DkFence                  oFence    = {};
	TBOOL                    bPending  = TFALSE;
	TUINT64                  uiSerial  = 0;
};

struct DKDEFERRED
{
	TUINT64 uiSerial;
	TINT    iKind; // 0 image memory, 1 buffer memory, 2 texture id
	DKALLOC oAlloc;
	TUINT32 uiId;
};

struct DKTARGET
{
	DkImage oColour;
	DkImage oDepth;
	DKALLOC oColourAlloc;
	DKALLOC oDepthAlloc;
	TUINT32 uiTexture = 0; // descriptor id of the colour image, to sample it
	TINT    iWidth    = 0;
	TINT    iHeight   = 0;
	TINT    iSamples  = 0;
};

// Hardware A/B switches, from deko3d.ini in the data root (key=0/1 lines). The defaults are the intended renderer;
// the switches let the console compare against the conservative choice without a rebuild.
struct DKOPTIONS
{
	TBOOL bZcull            = TTRUE;  // Plume notes ZCull dropping depth-biased decals in SwitchWakerHD: check decals
	TBOOL bColourCompression = TTRUE; // hardware compression of colour render targets
	TBOOL bDepthCompression = TTRUE;  // hardware compression of depth (SwitchWakerHD left it unverified)
	TBOOL bFlushSubmits     = TTRUE;  // dkQueueFlush after each submit (flushsubmits)
	TBOOL bLateAcquire      = TTRUE;  // the swapchain image acquired when first drawn into, after submitting the scene (lateacquire)
	TBOOL bTiledCache       = TTRUE;  // Maxwell's binning (tiled caching): 0.85 ms less GPU time a frame on the console (kit, 2026-12-15)
	TBOOL bBench            = TFALSE; // per-frame timings to deko3d-bench.csv
	TBOOL bReadback         = TFALSE; // debug: logs pixels of the back buffer every 600 frames
	TBOOL bClocks           = TTRUE;  // logs the CPU, GPU and memory clocks at start-up and with each [dkbench] line
	TBOOL bGpuTimers        = TFALSE; // GPU time of each pass ([gpupass] line), with bench
	TBOOL bDeferSceneClear  = TTRUE;  // the scene target's clear waits for the viewport's: one full MSAA clear a frame
	TBOOL bShaderResolve    = TFALSE; // the full-size MSAA resolve as a draw instead of the 2D engine's (1.14 ms there); off until the console compares them
	TINT  iSkyDefer         = 1;      // the sky drawn after the opaque scene at the far plane (BeginSkyCapture); 2: captured, drawn at once (debug)

	// Draws recorded before the list is handed to the GPU, so it can start on the frame (SwitchWakerHD measured 1024
	// better than smaller lists on the console with thousands of draws; Barnyard has a few hundred)
	TUINT32 uiDrawsPerSubmit = 32;
};

// GPU pass timing (deko3d.ini gputimers=1, with bench=1): a timestamp after each order table's flush and each phase of
// a world frame. A pass's time is its mark's timestamp less the previous one's, so it includes any time the GPU waited
// for the CPU to hand over commands: the passes add up to the GPU frame
static constexpr TUINT32 DK_GPU_MARKS        = 64;
static constexpr TUINT32 DK_TIMESTAMP_STRIDE = 64 + DK_GPU_MARKS * 16; // frame start, scene end, frame end, the marks
// Frame pacing: the serial of the latest frame the GPU finished (16 bytes), then per serial (a ring) the GPU's
// timestamps of the frame's start and end (16 bytes each)
static constexpr TUINT32 DK_PACING_FRAMES = 64;
static constexpr TUINT32 DK_PACING_SIZE   = 16 + DK_PACING_FRAMES * 32;

struct DKGPUPASS
{
	const TCHAR* szName;
	TUINT64      uiNs;
	TUINT32      uiCount;
	TUINT64      uiVertices; // vertices (indices times instances) drawn since the previous mark, counted on the CPU
};

// CPU and GPU frame timings for the benchmark summary
struct DKTIMINGS
{
	static constexpr TUINT32 WINDOW = 600;
	TFLOAT  afFrameMs[ WINDOW ];  // present to present
	TFLOAT  afCpuMs[ WINDOW ];    // BeginScene to submit (recording)
	TFLOAT  afWaitMs[ WINDOW ];   // waiting for the GPU (fence) at the start of a frame slot
	TFLOAT  afGpuMs[ WINDOW ];    // GPU, first to last command of a frame
	TFLOAT  afGpuSceneMs[ WINDOW ]; // GPU, the 3D scene (before the resolve, scaled copy and GUI)
	TUINT32 uiCount = 0;
	TUINT64 uiLastPresentTick = 0;
	TUINT64 uiBeginSceneTick  = 0;
	TFLOAT  fLastWaitMs       = 0.0f;
	TINT    iCsv              = -1; // deko3d-bench.csv, written by the log thread
	TUINT64 uiDrawTicks       = 0; // inside the draw calls of the backend (state, bindings, constants, the draw), bench only
};

struct DKSTATS
{
	TUINT64 uiFrames;
	TUINT32 uiDraws, uiPrograms, uiTextureBinds, uiStateBinds, uiConstantUploads, uiConstantBytes, uiSubmits, uiBarriers;
	TUINT32 uiRenames, uiUploads;
	TUINT64 uiUploadBytes, uiRingPeak;
	TUINT64 uiGpuFrameNs, uiGpuSceneNs;
};

struct DKSTATE
{
	DkDevice hDevice = TNULL;
	DkQueue  hQueue  = TNULL;
	DkCmdBuf hCmd    = TNULL;

	DkMemBlock hCodeMem = TNULL;
	DkMemBlock hDataMem = TNULL;
	TUINT8*    pDataCpu = TNULL;
	DkGpuAddr  uiImageDescriptors   = 0;
	DkGpuAddr  uiSamplerDescriptors = 0;
	DkGpuAddr  uiPacingReport       = 0; // the serial of the latest frame the GPU finished (16 bytes)
	DkGpuAddr  uiTimestamps         = 0; // per frame slot: frame start, scene end, frame end (16 bytes each), then the marks
	const TCHAR* aaMarkNames[ DK_FRAMES ][ DK_GPU_MARKS ] = {};
	TUINT32      auiMarks[ DK_FRAMES ]                    = {};
	DKGPUPASS    aGpuPasses[ DK_GPU_MARKS ]               = {};
	TUINT64      uiVertices                               = 0; // vertices submitted, for the passes' counts
	TUINT64      uiVerticesAtMark                         = 0;
	TUINT32      uiGpuPassFrames                          = 0;
	DkShader   aShaders[ DK_NUM_SHADER_BLOBS ][ 2 ];

	DKHeapSet oImageHeaps;
	DKHeapSet oBufferHeaps;

	DKFRAME aFrames[ DK_FRAMES ];
	TUINT32 uiFrame          = 0;
	TUINT64 uiSerial         = 1; // serial of the frame being recorded
	TUINT64 uiCompletedSerial = 0; // every frame up to this one has finished on the GPU
	std::vector<DKDEFERRED> aDeferred;

	std::vector<DKTEXTURE> aTextures; // id == image descriptor; 0 is black, like GL's texture 0
	std::vector<TUINT32>   aFreeTextures;
	std::vector<DKBUFFER>  aBuffers;  // id 0 is none
	std::vector<TUINT32>   aFreeBuffers;
	std::vector<DKPROGRAM> aPrograms; // id 0 is none
	std::vector<TUINT32>   aFreePrograms;

	// Presentation
	DkSwapchain hSwapchain = TNULL;
	DkMemBlock  hSwapMem   = TNULL;
	DkImage     aSwapImages[ DK_SWAP_IMAGES ];
	TINT        iSwapSlot  = -1;
	TUINT32     uiSwapWidth  = 0;
	TUINT32     uiSwapHeight = 0;
	DkImage     oBackDepth;
	DKALLOC     oBackDepthAlloc;

	// Scene target and the resolve of its MSAA
	DKTARGET oScene;
	DKTARGET oResolve;

	// What the target bound now is
	TBOOL    bTargetBound   = TFALSE;
	TBOOL    bSceneClearPending = TFALSE; // the scene target's start-of-frame clear, not issued yet (DKFlushSceneClear)
	TBOOL    bSkyCapturing      = TFALSE; // between BeginSkyCapture and EndSkyCapture
	TBOOL    bSkyNotDeferrable  = TFALSE; // a captured draw wasn't sky-like: the capture is drawn at once
	TBOOL    bSkyPending        = TFALSE; // the captured sky waits for DKReplaySky
	TUINT32  uiSkyWords         = 0;
	TUINT32  uiSkyDeferred      = 0; // frames whose sky was drawn after the opaque scene, since start
	TUINT32  uiSkyEndedEarly    = 0; // captures ended by a Full barrier (drawn in place), since start
	TUINT32  uiSkySplit         = 0; // captures ended before an opaque draw (the sky still waits), since start
	TINT     iTargetSamples = 0;
	DkScissor oScissor      = { 0, 0, 16384, 16384 };
	DkViewport oViewport    = { 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 1.0f };
	DkGpuAddr  uiViewportConstants = 0;
	TUINT64    uiViewportConstantsSerial = ~0ull; // the frame whose ring holds them
	TINT       aViewportConstantsSize[ 2 ] = { 0, 0 };

	// Immediate draws
	DkGpuAddr uiRingVertex = 0;
	TUINT32   uiRingVertexSize = 0;
	DkGpuAddr uiRingIndex  = 0;
	TUINT32   uiRingIndexSize = 0;

	// Applied state
	GLuint    uiAppliedProgram = ~0u;
	const TGLInputLayout* pAppliedLayout = TNULL;
	TUINT32   auiAppliedStrides[ TRenderGLInterface::MAX_VERTEX_STREAMS ];
	DkGpuAddr auiAppliedVertexAddr[ TRenderGLInterface::MAX_VERTEX_STREAMS ];
	TUINT32   auiAppliedVertexSize[ TRenderGLInterface::MAX_VERTEX_STREAMS ];
	DkGpuAddr uiAppliedIndexAddr = ~0ull;
	DkIdxFormat eAppliedIndexFormat = DkIdxFormat_Uint16;
	DkResHandle auiAppliedTextures[ TRenderGLInterface::NUM_TEXTURE_STAGES ];
	DkGpuAddr uiAppliedConstants = 0;
	TUINT32   uiAppliedConstantSize = 0;
	TBOOL     bScissorDirty = TTRUE;

	TUINT32 uiPendingInvalidate = 0; // DkInvalidateFlags for a barrier before the next draw
	TBOOL   bPendingWait        = TFALSE; // the copy engine wrote images: the GPU waits for it before the next draw
	TBOOL   bSceneStamped       = TFALSE;

	DKOPTIONS oOptions;
	DKTIMINGS oTimings;
	TUINT32 uiDrawsInList       = 0;

	TINT iAnisotropy = 1;

	DKSTATS oStats;
	DKSTATS oLastStats;
};

static DKSTATE* s_pDK = TNULL;

// Debug (readback=1): the target binds, clears and blits of the frames whose back buffer is read back
static TBOOL s_bDKTrace = TFALSE;
static TCHAR s_szDKTrace[ 4096 ];
static TINT  s_iDKTraceLen = 0;
#define DKTRACE( ... )                                                                                                    \
	do {                                                                                                                  \
		if ( s_bDKTrace && s_iDKTraceLen < TINT( sizeof( s_szDKTrace ) ) - 64 )                                           \
			s_iDKTraceLen += snprintf( s_szDKTrace + s_iDKTraceLen, sizeof( s_szDKTrace ) - s_iDKTraceLen, __VA_ARGS__ ); \
	} while ( 0 )

static void DKDebugCallback( void* a_pUserData, const char* a_szContext, DkResult a_eResult, const char* a_szMessage )
{
	TERROR( "deko3d %s in %s (%d): %s\n", a_eResult == DkResult_Success ? "warning" : "error", a_szContext ? a_szContext : "?", TINT( a_eResult ), a_szMessage ? a_szMessage : "" );
	// deko3d aborts after an error: write the log out first
	if ( a_eResult != DkResult_Success ) Switch_LogFlush();
}

//-----------------------------------------------------------------------------
// The ring: CPU-written memory of the frame being recorded
//-----------------------------------------------------------------------------
static TBOOL DKAddRingChunk( DKFRAME& a_rFrame, TUINT32 a_uiMinSize )
{
	DKRINGCHUNK oChunk;
	oChunk.uiSize = TMath::Max( DK_RING_CHUNK, DKAlignUp( a_uiMinSize, 0x10000 ) );

	DkMemBlockMaker oMaker;
	dkMemBlockMakerDefaults( &oMaker, s_pDK->hDevice, oChunk.uiSize );
	oMaker.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
	oChunk.hMem  = dkMemBlockCreate( &oMaker );

	if ( !oChunk.hMem )
		return TFALSE;

	oChunk.pCpu  = TSTATICCAST( TUINT8, dkMemBlockGetCpuAddr( oChunk.hMem ) );
	oChunk.uiGpu = dkMemBlockGetGpuAddr( oChunk.hMem );
	a_rFrame.aChunks.push_back( oChunk );
	return TTRUE;
}

static void* DKRingAlloc( TUINT32 a_uiSize, TUINT32 a_uiAlign, DkGpuAddr& a_ruiGpu )
{
	DKFRAME& rFrame = s_pDK->aFrames[ s_pDK->uiFrame ];

	for ( ;; )
	{
		if ( rFrame.uiChunk < rFrame.aChunks.size() )
		{
			DKRINGCHUNK&  rChunk = rFrame.aChunks[ rFrame.uiChunk ];
			const TUINT32 uiAt   = DKAlignUp( rFrame.uiOffset, a_uiAlign );

			if ( TUINT64( uiAt ) + a_uiSize <= rChunk.uiSize )
			{
				rFrame.uiOffset = uiAt + a_uiSize;
				rFrame.uiUsed += a_uiSize;
				a_ruiGpu = rChunk.uiGpu + uiAt;
				return rChunk.pCpu + uiAt;
			}

			rFrame.uiChunk++;
			rFrame.uiOffset = 0;
			continue;
		}

		if ( !DKAddRingChunk( rFrame, a_uiSize + a_uiAlign ) )
		{
			TERROR( "deko3d: ring allocation of %u bytes failed\n", a_uiSize );
			a_ruiGpu = 0;
			return TNULL;
		}
	}
}

static void DKCmdAddMem( void* a_pUserData, DkCmdBuf a_hCmd, size_t a_uiMinSize )
{
	const TUINT32 uiSize = TMath::Max( DK_CMD_GRAIN, DKAlignUp( TUINT32( a_uiMinSize ), 0x1000 ) );
	DkGpuAddr     uiGpu;
	TUINT8*       pCpu   = TSTATICCAST( TUINT8, DKRingAlloc( uiSize, 0x100, uiGpu ) );

	if ( !pCpu )
		return;

	DKFRAME&     rFrame = s_pDK->aFrames[ s_pDK->uiFrame ];
	DKRINGCHUNK& rChunk = rFrame.aChunks[ rFrame.uiChunk ];
	dkCmdBufAddMemory( a_hCmd, rChunk.hMem, TUINT32( pCpu - rChunk.pCpu ), uiSize );
}

// The scene target starts each frame cleared (colour black, depth 1, stencil 0). The world's viewport clears the
// whole target again before its first draw, so with deferclear=1 BeginSceneTarget only notes the clear: a following
// ClearRegion of the whole target with colour and depth takes its place (one full 4x MSAA clear a frame instead of two,
// measured at about 1 ms of GPU time for both on the console), and anything else that touches the target first (a
// draw, a rebind, a barrier, the resolve) issues it as before
static void DKFlushSceneClear()
{
	DKSTATE& d = *s_pDK;
	if ( !d.bSceneClearPending ) return;

	d.bSceneClearPending = TFALSE;
	const DkScissor oAll = { 0, 0, 16384, 16384 };
	dkCmdBufSetScissors( d.hCmd, 0, &oAll, 1 );
	d.bScissorDirty = TTRUE;
	dkCmdBufClearColorFloat( d.hCmd, 0, DkColorMask_RGBA, 0.0f, 0.0f, 0.0f, 1.0f );
	dkCmdBufClearDepthStencil( d.hCmd, true, 1.0f, 0xFF, 0 );
}

// The sky's recorded commands (BeginSkyCapture): its draws and the state they set (512 KiB; deko3d aborts the program
// if a capture outgrows its storage)
static TUINT32 s_auiSkyWords[ 131072 ];
static void    DKGpuMark( const char* a_szName );

// Draws the recorded sky now. Its draws are at the far plane and depth tested (LESS or LEQUAL, no depth writes): every
// pixel the opaque, depth-writing draws since then covered fails, as it was covered over the sky before
static void DKReplaySky()
{
	DKSTATE& d = *s_pDK;
	if ( !d.bSkyPending ) return;

	d.bSkyPending = TFALSE;
	DKGpuMark( "before sky" );
	dkCmdBufReplayCmds( d.hCmd, s_auiSkyWords, d.uiSkyWords );
	DKGpuMark( "sky (deferred)" );

	// The replay changed the GPU's state behind the cache. It can come in the middle of a draw's DKFlushState (a
	// barrier), which goes on without sending everything again, so the viewport the capture moved to the far plane
	// is set back here
	dkCmdBufSetViewports( d.hCmd, 0, &d.oViewport, 1 );
	TRenderGLInterface::Interface()->InvalidateStateCache();
	d.bScissorDirty = TTRUE;
}

// A Full barrier can't be captured: deko3d signs off a GPFIFO entry there, and during a capture that entry points at
// stale command memory (the GPU hangs; the next swapchain acquire fails). The capture ends before it and is drawn
// at once, where it was recorded, which draws this frame's sky as without skydefer (the far-plane depth passes
// everywhere the sky drew first)
static void DKEndSkyCaptureEarly()
{
	DKSTATE& d = *s_pDK;
	if ( !d.bSkyCapturing ) return;

	d.uiSkyWords    = dkCmdBufEndCaptureCmds( d.hCmd );
	d.bSkyCapturing = TFALSE;
	d.bSkyPending   = d.uiSkyWords != 0;
	d.uiSkyEndedEarly++;
	DKReplaySky();
}

// What waits must be drawn before the target is used otherwise: the scene's clear, then the sky
static void DKFlushPending()
{
	DKFlushSceneClear();
	DKReplaySky();
}

static void DKBarrier( DkBarrier a_eMode, TUINT32 a_uiInvalidate )
{
	if ( a_eMode == DkBarrier_Full )
		DKEndSkyCaptureEarly();

	DKFlushPending();

	// The copy and 2D engines read memory, and the next draws may sample what was drawn: with tiled caching on, the
	// tiles are written out first (as Plume does). Every barrier, not only Full ones: the MSAA resolve (2D engine)
	// follows a Fragments barrier
	if ( s_pDK->oOptions.bTiledCache )
		dkCmdBufTiledCacheOp( s_pDK->hCmd, DkTiledCacheOp_Flush );

	dkCmdBufBarrier( s_pDK->hCmd, a_eMode, a_uiInvalidate );
	s_pDK->oStats.uiBarriers++;
}

// A GPU timestamp named a_szName (a string that lives as long as the program) in the frame being recorded
static void DKGpuMark( const char* a_szName )
{
	if ( !s_pDK || !s_pDK->oOptions.bGpuTimers || !s_pDK->oOptions.bBench ) return;

	DKSTATE& d = *s_pDK;

	if ( !TRenderInterface::GetSingleton()->IsInScene() || d.auiMarks[ d.uiFrame ] >= DK_GPU_MARKS || d.bSkyCapturing ) return;

	const TUINT32 i = d.auiMarks[ d.uiFrame ]++;
	d.aaMarkNames[ d.uiFrame ][ i ] = a_szName;

	for ( DKGPUPASS& rPass : d.aGpuPasses )
	{
		if ( rPass.szName && rPass.szName != a_szName ) continue;
		rPass.szName = a_szName;
		rPass.uiVertices += d.uiVertices - d.uiVerticesAtMark;
		break;
	}
	d.uiVerticesAtMark = d.uiVertices;
	dkCmdBufReportCounter( d.hCmd, DkCounter_Timestamp, d.uiTimestamps + d.uiFrame * DK_TIMESTAMP_STRIDE + 64 + i * 16 );
}

static void DKSubmit()
{
	DkCmdList hList = dkCmdBufFinishList( s_pDK->hCmd );
	dkQueueSubmitCommands( s_pDK->hQueue, hList );
	// Hand the commands to the GPU now: a submitted list otherwise waits in the queue until its flush threshold or a
	// later queue operation. On the console the GPU began each frame only when the next frame started, 16.5 ms after
	// its present, which hid behind the swapchain's queue at pacing=0 and cost a refresh of latency (2026-12-16)
	if ( s_pDK->oOptions.bFlushSubmits ) dkQueueFlush( s_pDK->hQueue );
	s_pDK->uiDrawsInList = 0;
	s_pDK->oStats.uiSubmits++;
}

static void DKProcessDeferred()
{
	DKSTATE& d = *s_pDK;

	for ( size_t i = 0; i < d.aDeferred.size(); )
	{
		DKDEFERRED& rDeferred = d.aDeferred[ i ];

		if ( rDeferred.uiSerial > d.uiCompletedSerial )
		{
			i++;
			continue;
		}

		if ( rDeferred.iKind == 0 ) d.oImageHeaps.Free( rDeferred.oAlloc );
		else if ( rDeferred.iKind == 1 ) d.oBufferHeaps.Free( rDeferred.oAlloc );
		else
		{
			d.aTextures[ rDeferred.uiId ] = DKTEXTURE();
			d.aFreeTextures.push_back( rDeferred.uiId );
		}

		d.aDeferred[ i ] = d.aDeferred.back();
		d.aDeferred.pop_back();
	}
}

// State every draw relies on, sent at the start of each command buffer (raw draws like the legal notice don't go
// through DKFlushState)
static void DKBindPersistent()
{
	DKSTATE& d = *s_pDK;
	dkCmdBufBindImageDescriptorSet( d.hCmd, d.uiImageDescriptors, DK_MAX_IMAGES );
	dkCmdBufBindSamplerDescriptorSet( d.hCmd, d.uiSamplerDescriptors, DK_NUM_SAMPLERS );

	if ( d.oOptions.bTiledCache )
		dkCmdBufTiledCacheOp( d.hCmd, DkTiledCacheOp_Enable );
}

// Starts recording into the current frame slot, once the GPU is done with what it held
static void DKBeginFrameSlot()
{
	DKSTATE& d      = *s_pDK;
	DKFRAME& rFrame = d.aFrames[ d.uiFrame ];

	if ( rFrame.bPending )
	{
		const TUINT64 uiWaitStart = armGetSystemTick();
		dkFenceWait( &rFrame.oFence, -1 );
		d.oTimings.fLastWaitMs = armTicksToNs( armGetSystemTick() - uiWaitStart ) / 1000000.0f;
		rFrame.bPending = TFALSE;

		// The GPU time of that frame. Each report is the counter's value and the time it was written
		const TUINT64* pTimestamps = TREINTERPRETCAST( const TUINT64*, d.pDataCpu + ( d.uiTimestamps - dkMemBlockGetGpuAddr( d.hDataMem ) ) + d.uiFrame * DK_TIMESTAMP_STRIDE );

		d.oStats.uiGpuFrameNs = pTimestamps[ 5 ] > pTimestamps[ 1 ] ? dkTimestampToNs( pTimestamps[ 5 ] - pTimestamps[ 1 ] ) : 0;
		d.oStats.uiGpuSceneNs = pTimestamps[ 3 ] > pTimestamps[ 1 ] ? dkTimestampToNs( pTimestamps[ 3 ] - pTimestamps[ 1 ] ) : 0;

		// Each pass: its mark less the previous one (the frame's start for the first)
		if ( d.auiMarks[ d.uiFrame ] )
		{
			TUINT64 uiPrevious = pTimestamps[ 1 ];

			for ( TUINT32 i = 0; i < d.auiMarks[ d.uiFrame ]; i++ )
			{
				const TUINT64 uiStamp = pTimestamps[ 8 + i * 2 + 1 ];
				const TCHAR*  szName  = d.aaMarkNames[ d.uiFrame ][ i ];

				for ( DKGPUPASS& rPass : d.aGpuPasses )
				{
					if ( rPass.szName && rPass.szName != szName ) continue;
					rPass.szName = szName;
					rPass.uiNs += uiStamp > uiPrevious ? dkTimestampToNs( uiStamp - uiPrevious ) : 0;
					rPass.uiCount++;
					break;
				}

				uiPrevious = TMath::Max( uiPrevious, uiStamp );
			}

			d.auiMarks[ d.uiFrame ] = 0;
			d.uiGpuPassFrames++;
		}
	}

	d.uiCompletedSerial = TMath::Max( d.uiCompletedSerial, rFrame.uiSerial );

	d.oStats.uiRingPeak = TMath::Max( d.oStats.uiRingPeak, rFrame.uiUsed );
	rFrame.uiChunk  = 0;
	rFrame.uiOffset = 0;
	rFrame.uiUsed   = 0;
	rFrame.uiSerial = d.uiSerial;

	// A loading frame grew the ring: give the rest back
	while ( rFrame.aChunks.size() > 2 )
	{
		dkMemBlockDestroy( rFrame.aChunks.back().hMem );
		rFrame.aChunks.pop_back();
	}

	DKProcessDeferred();

	dkCmdBufClear( d.hCmd );
	DKCmdAddMem( TNULL, d.hCmd, DK_CMD_GRAIN );
	DKBindPersistent();
}

// Lets the GPU finish everything recorded so far and starts the current frame's memory over (long loads)
static void DKDrain()
{
	DKSTATE& d = *s_pDK;

	DKSubmit();
	dkQueueWaitIdle( d.hQueue );

	for ( DKFRAME& rFrame : d.aFrames )
		rFrame.bPending = TFALSE;

	d.uiCompletedSerial = d.uiSerial - 1;
	DKFRAME& rFrame     = d.aFrames[ d.uiFrame ];
	rFrame.uiSerial     = d.uiCompletedSerial; // what was recorded for this frame so far is done too
	rFrame.uiChunk      = 0;
	rFrame.uiOffset     = 0;
	rFrame.uiUsed       = 0;

	// The deferred frees of this frame were waiting for it
	d.uiCompletedSerial = d.uiSerial;
	DKProcessDeferred();
	d.uiCompletedSerial = d.uiSerial - 1;

	dkCmdBufClear( d.hCmd );
	DKCmdAddMem( TNULL, d.hCmd, DK_CMD_GRAIN );
	DKBindPersistent();
}

//-----------------------------------------------------------------------------
// Images
//-----------------------------------------------------------------------------
static TUINT32 DKAllocTextureId()
{
	DKSTATE& d = *s_pDK;

	if ( !d.aFreeTextures.empty() )
	{
		const TUINT32 uiId = d.aFreeTextures.back();
		d.aFreeTextures.pop_back();
		return uiId;
	}

	if ( d.aTextures.size() >= DK_MAX_IMAGES )
	{
		TERROR( "deko3d: more than %u textures\n", DK_MAX_IMAGES );
		return 0;
	}

	d.aTextures.emplace_back();
	return TUINT32( d.aTextures.size() - 1 );
}

static void DKWriteImageDescriptor( TUINT32 a_uiId, const DkImage* a_pImage )
{
	DkImageView oView;
	dkImageViewDefaults( &oView, a_pImage );

	DkImageDescriptor oDescriptor;
	dkImageDescriptorInitialize( &oDescriptor, &oView, false, false );

	// The id was free: no GPU work in flight reads this descriptor, the cache is invalidated before the next draw
	TUtil::MemCopy( s_pDK->pDataCpu + a_uiId * sizeof( DkImageDescriptor ), &oDescriptor, sizeof( oDescriptor ) );
	s_pDK->uiPendingInvalidate |= DkInvalidateFlags_Descriptors;
}

static TBOOL DKInitImage( DkImage& a_rImage, DKALLOC& a_rAlloc, TUINT32 a_uiWidth, TUINT32 a_uiHeight, TUINT32 a_uiLevels, DkImageFormat a_eFormat, TUINT32 a_uiFlags, TINT a_iSamples, TUINT32 a_uiTileRows )
{
	DkImageLayoutMaker oMaker;
	dkImageLayoutMakerDefaults( &oMaker, s_pDK->hDevice );
	oMaker.flags         = a_uiFlags;
	oMaker.format        = a_eFormat;
	oMaker.dimensions[ 0 ] = a_uiWidth;
	oMaker.dimensions[ 1 ] = a_uiHeight;
	oMaker.mipLevels     = a_uiLevels;

	if ( a_iSamples > 1 )
	{
		oMaker.type   = DkImageType_2DMS;
		oMaker.msMode = a_iSamples >= 8 ? DkMsMode_8x : a_iSamples >= 4 ? DkMsMode_4x : DkMsMode_2x;
	}

	if ( a_uiTileRows )
	{
		oMaker.flags |= DkImageFlags_CustomTileSize;
		oMaker.tileSize = DkTileSize( DKLevel0TileH( a_uiTileRows ) );
	}

	DkImageLayout oLayout;
	dkImageLayoutInitialize( &oLayout, &oMaker );

	const TUINT64 uiSize = dkImageLayoutGetSize( &oLayout );

	if ( uiSize > 0x7FFFFFFF || !s_pDK->oImageHeaps.Alloc( TUINT32( uiSize ), dkImageLayoutGetAlignment( &oLayout ), a_rAlloc ) )
		return TFALSE;

	dkImageInitialize( &a_rImage, &oLayout, s_pDK->oImageHeaps.GetMem( a_rAlloc ), a_rAlloc.uiOffset );
	return TTRUE;
}

static void DKFreeImageMemory( DKALLOC& a_rAlloc )
{
	if ( a_rAlloc.iHeap < 0 ) return;
	s_pDK->aDeferred.push_back( { s_pDK->uiSerial, 0, a_rAlloc, 0 } );
	a_rAlloc = DKALLOC();
}

static TUINT32 DKCreateTexture( TUINT32 a_uiWidth, TUINT32 a_uiHeight, TUINT32 a_uiLevels, DkImageFormat a_eFormat )
{
	const TUINT32 uiId = DKAllocTextureId();

	if ( !uiId )
		return 0;

	DKTEXTURE&    rTexture   = s_pDK->aTextures[ uiId ];
	const TBOOL   bCompressed = a_eFormat == DkImageFormat_RGBA_BC1 || a_eFormat == DkImageFormat_RGBA_BC2 || a_eFormat == DkImageFormat_RGBA_BC3;
	const TUINT32 uiRows     = bCompressed ? ( a_uiHeight + 3 ) / 4 : a_uiHeight;

	if ( !DKInitImage( rTexture.oImage, rTexture.oAlloc, a_uiWidth, a_uiHeight, a_uiLevels, a_eFormat, 0, 0, uiRows ) )
	{
		s_pDK->aFreeTextures.push_back( uiId );
		return 0;
	}

	rTexture.bUsed     = TTRUE;
	rTexture.uiWidth   = a_uiWidth;
	rTexture.uiHeight  = a_uiHeight;
	rTexture.uiLevels  = a_uiLevels;
	rTexture.eFormat   = a_eFormat;
	rTexture.uiLastUse = 0;
	DKWriteImageDescriptor( uiId, &rTexture.oImage );

	return uiId;
}

// Copies one level from the ring into the texture. a_uiRowLength 0 is tightly packed
static void DKUploadLevel( TUINT32 a_uiId, TUINT32 a_uiLevel, const void* a_pData, TUINT32 a_uiSize )
{
	DKSTATE&   d        = *s_pDK;
	DKTEXTURE& rTexture = d.aTextures[ a_uiId ];

	DkGpuAddr uiGpu;
	void*     pStaging = DKRingAlloc( a_uiSize, 0x100, uiGpu );

	if ( !pStaging )
		return;

	TUtil::MemCopy( pStaging, a_pData, a_uiSize );

	DkImageView oView;
	dkImageViewDefaults( &oView, &rTexture.oImage );
	oView.mipLevelOffset = TUINT8( a_uiLevel );
	oView.mipLevelCount  = 1;

	const DkCopyBuf  oSource = { uiGpu, 0, 0 };
	const DkImageRect oRect  = { 0, 0, 0, TMath::Max( rTexture.uiWidth >> a_uiLevel, 1u ), TMath::Max( rTexture.uiHeight >> a_uiLevel, 1u ), 1 };
	dkCmdBufCopyBufferToImage( d.hCmd, &oSource, &oView, &oRect, 0 );

	d.uiPendingInvalidate |= DkInvalidateFlags_Image;
	d.bPendingWait = TTRUE;
	d.oStats.uiUploads++;
	d.oStats.uiUploadBytes += a_uiSize;
}

// The copies to a texture that the GPU may still read wait for the reads
static void DKBeforeTextureWrite( TUINT32 a_uiId )
{
	DKSTATE& d = *s_pDK;

	if ( d.aTextures[ a_uiId ].uiLastUse > d.uiCompletedSerial )
		DKBarrier( DkBarrier_Full, 0 );
}

static void DKAfterUploads()
{
	DKSTATE&      d      = *s_pDK;
	const DKFRAME& rFrame = d.aFrames[ d.uiFrame ];

	if ( rFrame.uiUsed > DK_DRAIN_RING_BYTES )
		DKDrain();
}

// Box filtered levels, what glGenerateMipmap gives for even sizes
static TUINT8* DKNextMip( const TUINT8* a_pSrc, TUINT32 a_uiWidth, TUINT32 a_uiHeight, TUINT32 a_uiNewWidth, TUINT32 a_uiNewHeight )
{
	TUINT8* pOut = TSTATICCAST( TUINT8, TMalloc( a_uiNewWidth * a_uiNewHeight * 4 ) );

	for ( TUINT32 y = 0; y < a_uiNewHeight; y++ )
	{
		const TUINT32 y0 = TMath::Min( y * 2, a_uiHeight - 1 ), y1 = TMath::Min( y * 2 + 1, a_uiHeight - 1 );

		for ( TUINT32 x = 0; x < a_uiNewWidth; x++ )
		{
			const TUINT32 x0 = TMath::Min( x * 2, a_uiWidth - 1 ), x1 = TMath::Min( x * 2 + 1, a_uiWidth - 1 );
			const TUINT8* a  = a_pSrc + ( y0 * a_uiWidth + x0 ) * 4;
			const TUINT8* b  = a_pSrc + ( y0 * a_uiWidth + x1 ) * 4;
			const TUINT8* c  = a_pSrc + ( y1 * a_uiWidth + x0 ) * 4;
			const TUINT8* e  = a_pSrc + ( y1 * a_uiWidth + x1 ) * 4;
			TUINT8*       o  = pOut + ( y * a_uiNewWidth + x ) * 4;

			for ( TINT k = 0; k < 4; k++ )
				o[ k ] = TUINT8( ( a[ k ] + b[ k ] + c[ k ] + e[ k ] + 2 ) >> 2 );
		}
	}

	return pOut;
}

static TUINT32 DKFullMipCount( TUINT32 a_uiWidth, TUINT32 a_uiHeight )
{
	TUINT32 uiLevels = 0;

	for ( TUINT32 uiSize = TMath::Max( a_uiWidth, a_uiHeight ); uiSize != 0; uiSize >>= 1 )
		uiLevels++;

	return uiLevels;
}

// An RGBA8 texture, with a full chain of box filtered levels if asked
static TUINT32 DKCreateRGBATexture( TUINT32 a_uiWidth, TUINT32 a_uiHeight, const TUINT8* a_pPixels, TBOOL a_bMipmaps )
{
	const TUINT32 uiLevels = a_bMipmaps ? DKFullMipCount( a_uiWidth, a_uiHeight ) : 1;
	const TUINT32 uiId     = DKCreateTexture( a_uiWidth, a_uiHeight, uiLevels, DkImageFormat_RGBA8_Unorm );

	if ( !uiId || !a_pPixels )
		return uiId;

	DKUploadLevel( uiId, 0, a_pPixels, a_uiWidth * a_uiHeight * 4 );

	const TUINT8* pPrevious = a_pPixels;
	TUINT32       uiWidth   = a_uiWidth;
	TUINT32       uiHeight  = a_uiHeight;

	for ( TUINT32 uiLevel = 1; uiLevel < uiLevels; uiLevel++ )
	{
		const TUINT32 uiNewWidth  = TMath::Max( uiWidth >> 1, 1u );
		const TUINT32 uiNewHeight = TMath::Max( uiHeight >> 1, 1u );
		TUINT8*       pLevel      = DKNextMip( pPrevious, uiWidth, uiHeight, uiNewWidth, uiNewHeight );

		DKUploadLevel( uiId, uiLevel, pLevel, uiNewWidth * uiNewHeight * 4 );

		if ( pPrevious != a_pPixels ) TFree( const_cast<TUINT8*>( pPrevious ) );
		pPrevious = pLevel;
		uiWidth   = uiNewWidth;
		uiHeight  = uiNewHeight;
	}

	if ( pPrevious != a_pPixels ) TFree( const_cast<TUINT8*>( pPrevious ) );

	DKAfterUploads();
	return uiId;
}

static void DKDestroyTexture( TUINT32 a_uiId )
{
	DKSTATE& d = *s_pDK;

	if ( a_uiId == 0 || a_uiId >= d.aTextures.size() || !d.aTextures[ a_uiId ].bUsed )
		return;

	DKTEXTURE& rTexture = d.aTextures[ a_uiId ];

	if ( !rTexture.bExternal )
		DKFreeImageMemory( rTexture.oAlloc );

	rTexture.bUsed = TFALSE;
	d.aDeferred.push_back( { d.uiSerial, 2, DKALLOC(), a_uiId } );
}

//-----------------------------------------------------------------------------
// Render targets
//-----------------------------------------------------------------------------
static void DKBindTarget( const DkImage* a_pColour, const DkImage* a_pDepth, TINT a_iSamples )
{
	DKSTATE& d = *s_pDK;
	DKFlushPending();

	DkImageView oColour, oDepth;
	dkImageViewDefaults( &oColour, a_pColour );
	const DkImageView* apColours[] = { &oColour };

	if ( a_pDepth )
		dkImageViewDefaults( &oDepth, a_pDepth );

	dkCmdBufBindRenderTargets( d.hCmd, apColours, 1, a_pDepth ? &oDepth : TNULL );

	DkMultisampleState oMultisample;
	dkMultisampleStateDefaults( &oMultisample );

	if ( a_iSamples > 1 )
	{
		oMultisample.mode           = a_iSamples >= 8 ? DkMsMode_8x : a_iSamples >= 4 ? DkMsMode_4x : DkMsMode_2x;
		oMultisample.rasterizerMode = oMultisample.mode;
	}

	// The standard sample positions of the mode: the defaults put every sample at the pixel's centre, which gives no
	// antialiasing on the console (Ryujinx ignores them). See Plume's msaaPositions (sasrt-nx, MIT)
	oMultisample.alphaToCoverageDither = false;
	dkMultisampleStateSetLocations( &oMultisample, TNULL, 0 );

	dkCmdBufBindMultisampleState( d.hCmd, &oMultisample );
	DKTRACE( " T%d@%u", a_pColour >= d.aSwapImages && a_pColour < d.aSwapImages + DK_SWAP_IMAGES ? TINT( a_pColour - d.aSwapImages ) : -1, d.oStats.uiDraws );
	d.bTargetBound   = TTRUE;
	d.iTargetSamples = a_iSamples;
}

static void DKDestroyTarget( DKTARGET& a_rTarget )
{
	if ( a_rTarget.uiTexture )
		DKDestroyTexture( a_rTarget.uiTexture );

	DKFreeImageMemory( a_rTarget.oColourAlloc );
	DKFreeImageMemory( a_rTarget.oDepthAlloc );
	a_rTarget = DKTARGET();
}

static TBOOL DKCreateTarget( DKTARGET& a_rTarget, TINT a_iWidth, TINT a_iHeight, TINT a_iSamples, TBOOL a_bDepth )
{
	// The colour is resolved or copied by the 2D engine
	const DKOPTIONS& rOptions     = s_pDK->oOptions;
	const TUINT32    uiColourFlags = DkImageFlags_UsageRender | DkImageFlags_Usage2DEngine | ( rOptions.bColourCompression ? DkImageFlags_HwCompression : 0 );
	const TUINT32    uiDepthFlags  = DkImageFlags_UsageRender | ( rOptions.bDepthCompression ? DkImageFlags_HwCompression : 0 );

	if ( !DKInitImage( a_rTarget.oColour, a_rTarget.oColourAlloc, a_iWidth, a_iHeight, 1, DkImageFormat_RGBA8_Unorm, uiColourFlags, a_iSamples, 0 ) )
		return TFALSE;

	if ( a_bDepth && !DKInitImage( a_rTarget.oDepth, a_rTarget.oDepthAlloc, a_iWidth, a_iHeight, 1, DkImageFormat_Z24S8, uiDepthFlags, a_iSamples, 0 ) )
		return TFALSE;

	// A single sample colour image is sampled by the scaled copy to the back buffer, a multisampled one by the
	// shader resolve (texelFetch)
	{
		a_rTarget.uiTexture = DKAllocTextureId();
		DKTEXTURE& rTexture = s_pDK->aTextures[ a_rTarget.uiTexture ];
		rTexture.bUsed      = TTRUE;
		rTexture.bExternal  = TTRUE;
		rTexture.oImage     = a_rTarget.oColour;
		rTexture.uiWidth    = a_iWidth;
		rTexture.uiHeight   = a_iHeight;
		rTexture.uiLevels   = 1;
		DKWriteImageDescriptor( a_rTarget.uiTexture, &rTexture.oImage );
	}

	a_rTarget.iWidth   = a_iWidth;
	a_rTarget.iHeight  = a_iHeight;
	a_rTarget.iSamples = a_iSamples;
	return TTRUE;
}

static void DKDestroySwapchain()
{
	DKSTATE& d = *s_pDK;

	if ( d.hSwapchain ) dkSwapchainDestroy( d.hSwapchain );
	if ( d.hSwapMem ) dkMemBlockDestroy( d.hSwapMem );
	d.hSwapchain = TNULL;
	d.hSwapMem   = TNULL;

	if ( d.oBackDepthAlloc.iHeap >= 0 )
		d.oImageHeaps.Free( d.oBackDepthAlloc );
}

static TBOOL DKCreateSwapchain( TUINT32 a_uiWidth, TUINT32 a_uiHeight )
{
	DKSTATE& d = *s_pDK;

	DkImageLayoutMaker oMaker;
	dkImageLayoutMakerDefaults( &oMaker, d.hDevice );
	oMaker.flags           = DkImageFlags_UsageRender | DkImageFlags_UsagePresent | DkImageFlags_Usage2DEngine | ( d.oOptions.bColourCompression ? DkImageFlags_HwCompression : 0 );
	oMaker.format          = DkImageFormat_RGBA8_Unorm;
	oMaker.dimensions[ 0 ] = a_uiWidth;
	oMaker.dimensions[ 1 ] = a_uiHeight;

	DkImageLayout oLayout;
	dkImageLayoutInitialize( &oLayout, &oMaker );

	const TUINT32 uiAlign = dkImageLayoutGetAlignment( &oLayout );
	const TUINT32 uiSize  = DKAlignUp( TUINT32( dkImageLayoutGetSize( &oLayout ) ), uiAlign );

	DkMemBlockMaker oMemMaker;
	dkMemBlockMakerDefaults( &oMemMaker, d.hDevice, DKAlignUp( uiSize * DK_SWAP_IMAGES, DK_MEMBLOCK_ALIGNMENT ) );
	oMemMaker.flags = DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image;
	d.hSwapMem      = dkMemBlockCreate( &oMemMaker );

	if ( !d.hSwapMem )
		return TFALSE;

	const DkImage* apImages[ DK_SWAP_IMAGES ];

	for ( TUINT32 i = 0; i < DK_SWAP_IMAGES; i++ )
	{
		dkImageInitialize( &d.aSwapImages[ i ], &oLayout, d.hSwapMem, i * uiSize );
		apImages[ i ] = &d.aSwapImages[ i ];
	}

	DkSwapchainMaker oSwapMaker;
	dkSwapchainMakerDefaults( &oSwapMaker, d.hDevice, nwindowGetDefault(), apImages, DK_SWAP_IMAGES );
	d.hSwapchain = dkSwapchainCreate( &oSwapMaker );

	if ( !d.hSwapchain )
		return TFALSE;

	dkSwapchainSetSwapInterval( d.hSwapchain, Switch_GetSwapInterval() );

	if ( !DKInitImage( d.oBackDepth, d.oBackDepthAlloc, a_uiWidth, a_uiHeight, 1, DkImageFormat_Z24S8, DkImageFlags_UsageRender | ( d.oOptions.bDepthCompression ? DkImageFlags_HwCompression : 0 ), 0, 0 ) )
		return TFALSE;

	d.uiSwapWidth  = a_uiWidth;
	d.uiSwapHeight = a_uiHeight;
	Switch_LogDiagnostic( "display", "deko3d swapchain %ux%u, %u images, swap interval %d\n", a_uiWidth, a_uiHeight, DK_SWAP_IMAGES, Switch_GetSwapInterval() );
	return TTRUE;
}

//-----------------------------------------------------------------------------
// GL enums
//-----------------------------------------------------------------------------
static DkBlendFactor DKBlendFactor( GLenum a_eFactor )
{
	switch ( a_eFactor )
	{
		case GL_ZERO: return DkBlendFactor_Zero;
		case GL_ONE: return DkBlendFactor_One;
		case GL_SRC_COLOR: return DkBlendFactor_SrcColor;
		case GL_ONE_MINUS_SRC_COLOR: return DkBlendFactor_InvSrcColor;
		case GL_SRC_ALPHA: return DkBlendFactor_SrcAlpha;
		case GL_ONE_MINUS_SRC_ALPHA: return DkBlendFactor_InvSrcAlpha;
		case GL_DST_ALPHA: return DkBlendFactor_DstAlpha;
		case GL_ONE_MINUS_DST_ALPHA: return DkBlendFactor_InvDstAlpha;
		case GL_DST_COLOR: return DkBlendFactor_DstColor;
		case GL_ONE_MINUS_DST_COLOR: return DkBlendFactor_InvDstColor;
		case GL_SRC_ALPHA_SATURATE: return DkBlendFactor_SrcAlphaSaturate;
		case GL_CONSTANT_COLOR: return DkBlendFactor_ConstColor;
		case GL_ONE_MINUS_CONSTANT_COLOR: return DkBlendFactor_InvConstColor;
		case GL_CONSTANT_ALPHA: return DkBlendFactor_ConstAlpha;
		case GL_ONE_MINUS_CONSTANT_ALPHA: return DkBlendFactor_InvConstAlpha;
		default: return DkBlendFactor_One;
	}
}

static DkBlendOp DKBlendOp( GLenum a_eOp )
{
	switch ( a_eOp )
	{
		case GL_FUNC_SUBTRACT: return DkBlendOp_Sub;
		case GL_FUNC_REVERSE_SUBTRACT: return DkBlendOp_RevSub;
		case GL_MIN: return DkBlendOp_Min;
		case GL_MAX: return DkBlendOp_Max;
		default: return DkBlendOp_Add;
	}
}

// GL_NEVER..GL_ALWAYS and DkCompareOp_Never..DkCompareOp_Always are in the same order
static DkCompareOp DKCompareOp( GLenum a_eFunc )
{
	return ( a_eFunc >= GL_NEVER && a_eFunc <= GL_ALWAYS ) ? DkCompareOp( a_eFunc - GL_NEVER + 1 ) : DkCompareOp_Always;
}

static DkStencilOp DKStencilOp( GLenum a_eOp )
{
	switch ( a_eOp )
	{
		case GL_ZERO: return DkStencilOp_Zero;
		case GL_REPLACE: return DkStencilOp_Replace;
		case GL_INCR: return DkStencilOp_Incr;
		case GL_DECR: return DkStencilOp_Decr;
		case GL_INVERT: return DkStencilOp_Invert;
		case GL_INCR_WRAP: return DkStencilOp_IncrWrap;
		case GL_DECR_WRAP: return DkStencilOp_DecrWrap;
		default: return DkStencilOp_Keep;
	}
}

static DkIdxFormat DKIndexFormat( GLenum a_eFormat )
{
	return a_eFormat == GL_UNSIGNED_INT ? DkIdxFormat_Uint32 : a_eFormat == GL_UNSIGNED_BYTE ? DkIdxFormat_Uint8 : DkIdxFormat_Uint16;
}

// GL_POINTS..GL_TRIANGLE_FAN and DkPrimitive_Points..DkPrimitive_TriangleFan have the same values
static DkPrimitive DKPrimitive( GLenum a_eTopology )
{
	return DkPrimitive( a_eTopology );
}

// The sampler descriptors: one for every filter and addressing combination of GetSamplerState
static TUINT32 DKSamplerIndex( TINT a_iMin, TINT a_iMag, TINT a_iMip, TINT a_iU, TINT a_iV )
{
	return ( ( ( a_iMin * 3 + a_iMag ) * 3 + a_iMip ) * ADDRESSINGMODE_NUMOF + a_iU ) * ADDRESSINGMODE_NUMOF + a_iV;
}

static void DKMakeSampler( TUINT32 a_uiIndex, TINT a_iAnisotropy, DkSamplerDescriptor& a_rDescriptor )
{
	const TINT iV   = a_uiIndex % ADDRESSINGMODE_NUMOF;
	const TINT iU   = ( a_uiIndex / ADDRESSINGMODE_NUMOF ) % ADDRESSINGMODE_NUMOF;
	const TINT iMip = ( a_uiIndex / ( ADDRESSINGMODE_NUMOF * ADDRESSINGMODE_NUMOF ) ) % 3;
	const TINT iMag = ( a_uiIndex / ( ADDRESSINGMODE_NUMOF * ADDRESSINGMODE_NUMOF * 3 ) ) % 3;
	const TINT iMin = a_uiIndex / ( ADDRESSINGMODE_NUMOF * ADDRESSINGMODE_NUMOF * 9 );

	// WRAP, MIRROR, CLAMP, BORDER: border is clamped to the edge like the GL renderer
	static const DkWrapMode s_aWrap[ ADDRESSINGMODE_NUMOF ] = { DkWrapMode_Repeat, DkWrapMode_MirroredRepeat, DkWrapMode_ClampToEdge, DkWrapMode_ClampToEdge };

	DkSampler oSampler;
	dkSamplerDefaults( &oSampler );
	oSampler.minFilter     = iMin == TRenderGLInterface::TEXTUREFILTER_LINEAR ? DkFilter_Linear : DkFilter_Nearest;
	oSampler.magFilter     = iMag == TRenderGLInterface::TEXTUREFILTER_LINEAR ? DkFilter_Linear : DkFilter_Nearest;
	oSampler.mipFilter     = iMip == TRenderGLInterface::TEXTUREFILTER_LINEAR ? DkMipFilter_Linear : iMip == TRenderGLInterface::TEXTUREFILTER_POINT ? DkMipFilter_Nearest : DkMipFilter_None;
	oSampler.wrapMode[ 0 ] = s_aWrap[ iU ];
	oSampler.wrapMode[ 1 ] = s_aWrap[ iV ];
	oSampler.wrapMode[ 2 ] = DkWrapMode_Repeat;

	// GL ignores the anisotropy without mipmaps too (the GL renderer only sets it on mipmapped samplers)
	if ( iMip != TRenderGLInterface::TEXTUREFILTER_NONE && a_iAnisotropy > 1 )
		oSampler.maxAnisotropy = TFLOAT( a_iAnisotropy );

	dkSamplerDescriptorInitialize( &a_rDescriptor, &oSampler );
}

static void DKLoadOptions( DKOPTIONS& a_rOptions )
{
#ifndef TOSHI_FINAL
	TCHAR szPath[ 256 ];
	snprintf( szPath, sizeof( szPath ), "%s/deko3d.ini", Switch_GetWriteRoot() );

	if ( FILE* pFile = fopen( szPath, "r" ) )
	{
		TCHAR szLine[ 128 ];

		while ( fgets( szLine, sizeof( szLine ), pFile ) )
		{
			TCHAR* pEquals = strchr( szLine, '=' );
			if ( !pEquals ) continue;

			*pEquals           = '\0';
			const TINT  iValue = atoi( pEquals + 1 );
			const TBOOL bValue = iValue != 0;

			if ( !strcmp( szLine, "zcull" ) ) a_rOptions.bZcull = bValue;
			else if ( !strcmp( szLine, "colourcompression" ) ) a_rOptions.bColourCompression = bValue;
			else if ( !strcmp( szLine, "depthcompression" ) ) a_rOptions.bDepthCompression = bValue;
			else if ( !strcmp( szLine, "tiledcache" ) ) a_rOptions.bTiledCache = bValue;
			else if ( !strcmp( szLine, "flushsubmits" ) ) a_rOptions.bFlushSubmits = bValue;
			else if ( !strcmp( szLine, "lateacquire" ) ) a_rOptions.bLateAcquire = bValue;
			else if ( !strcmp( szLine, "bench" ) ) a_rOptions.bBench = g_bBnxTaskBench = bValue;
			else if ( !strcmp( szLine, "readback" ) ) a_rOptions.bReadback = bValue;
			else if ( !strcmp( szLine, "clocks" ) ) a_rOptions.bClocks = bValue;
			else if ( !strcmp( szLine, "gputimers" ) ) a_rOptions.bGpuTimers = bValue;
			else if ( !strcmp( szLine, "deferclear" ) ) a_rOptions.bDeferSceneClear = bValue;
			else if ( !strcmp( szLine, "shaderresolve" ) ) a_rOptions.bShaderResolve = bValue;
			else if ( !strcmp( szLine, "skydefer" ) ) a_rOptions.iSkyDefer = iValue;
			else if ( !strcmp( szLine, "prefetch" ) ) g_bBnxPrefetch = bValue;
			else if ( !strcmp( szLine, "submitdraws" ) && iValue >= 16 ) a_rOptions.uiDrawsPerSubmit = TUINT32( iValue );
			else if ( !strcmp( szLine, "profile" ) && bValue ) Switch_ProfilerStart();
		}

		fclose( pFile );
	}
#endif

	Switch_LogDiagnostic( "deko3d", "Options: zcull %d, colour compression %d, depth compression %d, tiled cache %d, bench %d, draws per submit %u\n",
	                      a_rOptions.bZcull, a_rOptions.bColourCompression, a_rOptions.bDepthCompression, a_rOptions.bTiledCache, a_rOptions.bBench,
	                      a_rOptions.uiDrawsPerSubmit );
}

// The clocks the frame times were taken at: benchmarks count only at stock clocks (CPU 1020 MHz; GPU 768 MHz docked,
// 307.2/384/460.8 MHz handheld; memory 1600 MHz docked, 1331 MHz handheld on some models)
static void DKLogClocks( const TCHAR* a_szWhen )
{
	TUINT32 auiHz[ 3 ] = {};

	// clkrst (system 8.0.0 and later). Not pcv: Ryujinx stops on pcv's GetClockRate, which it doesn't implement
	if ( R_FAILED( clkrstInitialize() ) )
	{
		Switch_LogDiagnostic( "clocks", "%s: not available\n", a_szWhen );
		return;
	}

	const PcvModuleId aeModules[ 3 ] = { PcvModuleId_CpuBus, PcvModuleId_GPU, PcvModuleId_EMC };
	for ( TINT i = 0; i < 3; i++ )
	{
		ClkrstSession oSession;
		if ( R_SUCCEEDED( clkrstOpenSession( &oSession, aeModules[ i ], 3 ) ) )
		{
			clkrstGetClockRate( &oSession, &auiHz[ i ] );
			clkrstCloseSession( &oSession );
		}
	}

	clkrstExit();

	Switch_LogDiagnostic( "clocks", "%s: CPU %.1f MHz, GPU %.1f MHz, memory %.1f MHz\n", a_szWhen, auiHz[ 0 ] / 1e6, auiHz[ 1 ] / 1e6, auiHz[ 2 ] / 1e6 );
}

// Average, 99th percentile and worst of a window of timings
static void DKSummarise( TFLOAT* a_pValues, TUINT32 a_uiCount, TFLOAT& a_rAverage, TFLOAT& a_rP99, TFLOAT& a_rMax )
{
	TFLOAT fSum = 0.0f;
	for ( TUINT32 i = 0; i < a_uiCount; i++ ) fSum += a_pValues[ i ];
	a_rAverage = a_uiCount ? fSum / a_uiCount : 0.0f;

	// Partial selection sort of the top 1 % (the window is 600 frames: 6 values)
	const TUINT32 uiTop = TMath::Max( a_uiCount / 100, 1u );
	for ( TUINT32 i = 0; i < uiTop && i < a_uiCount; i++ )
	{
		TUINT32 uiMax = i;
		for ( TUINT32 j = i + 1; j < a_uiCount; j++ )
			if ( a_pValues[ j ] > a_pValues[ uiMax ] ) uiMax = j;
		const TFLOAT f = a_pValues[ i ]; a_pValues[ i ] = a_pValues[ uiMax ]; a_pValues[ uiMax ] = f;
	}

	a_rMax = a_uiCount ? a_pValues[ 0 ] : 0.0f;
	a_rP99 = a_uiCount ? a_pValues[ uiTop - 1 ] : 0.0f;
}

// Called at each present: one frame's timings, a summary line every DKTIMINGS::WINDOW frames
static void DKRecordTimings( TUINT64 a_uiSubmitTick )
{
	DKSTATE&   d = *s_pDK;
	DKTIMINGS& t = d.oTimings;

	const TUINT64 uiNow    = armGetSystemTick();
	const TFLOAT  fFrameMs = t.uiLastPresentTick ? armTicksToNs( uiNow - t.uiLastPresentTick ) / 1000000.0f : 0.0f;
	const TFLOAT  fCpuMs   = t.uiBeginSceneTick ? armTicksToNs( a_uiSubmitTick - t.uiBeginSceneTick ) / 1000000.0f : 0.0f;
	t.uiLastPresentTick    = uiNow;

	if ( fFrameMs <= 0.0f )
		return;

	// The GPU times are those of the frame whose fence was waited for last (two frames ago)
	const TUINT32 i     = t.uiCount++;
	t.afFrameMs[ i ]    = fFrameMs;
	t.afCpuMs[ i ]      = fCpuMs;
	t.afWaitMs[ i ]     = t.fLastWaitMs;
	t.afGpuMs[ i ]      = d.oStats.uiGpuFrameNs / 1000000.0f;
	t.afGpuSceneMs[ i ] = d.oStats.uiGpuSceneNs / 1000000.0f;

	if ( t.iCsv >= 0 )
	{
		TCHAR      szLine[ 160 ];
		const TINT iLen = snprintf( szLine, sizeof( szLine ), "%llu,%.3f,%.3f,%.3f,%.3f,%.3f,%u,%u\n", (unsigned long long)d.oStats.uiFrames, fFrameMs, fCpuMs,
		                            t.fLastWaitMs, t.afGpuMs[ i ], t.afGpuSceneMs[ i ], d.oStats.uiDraws, d.oStats.uiBarriers );
		Switch_FileAppendAsync( t.iCsv, szLine, iLen );
	}

	if ( t.uiCount < DKTIMINGS::WINDOW )
		return;

	// Frames over the budget of the swap interval in use (16.7 ms at 60 FPS, 33.3 ms at 30 FPS), with a 10 % margin
	const TFLOAT fBudget = Switch_GetSwapInterval() * 16.667f * 1.1f;
	TUINT32      uiSlow  = 0;
	for ( TUINT32 k = 0; k < t.uiCount; k++ ) uiSlow += t.afFrameMs[ k ] > fBudget;

	TFLOAT fAvg[ 5 ], fP99[ 5 ], fMax[ 5 ];
	TFLOAT* apWindows[ 5 ] = { t.afFrameMs, t.afCpuMs, t.afWaitMs, t.afGpuMs, t.afGpuSceneMs };
	for ( TINT k = 0; k < 5; k++ ) DKSummarise( apWindows[ k ], t.uiCount, fAvg[ k ], fP99[ k ], fMax[ k ] );

	Switch_LogDiagnostic( "dkbench", "%u frames, swap interval %d: frame %.2f/%.2f/%.2f ms (avg/p99/max), %u over %.1f ms; CPU record %.2f/%.2f/%.2f; "
	                                 "GPU wait %.2f/%.2f/%.2f; GPU frame %.2f/%.2f/%.2f; GPU scene %.2f/%.2f/%.2f\n",
	                      t.uiCount, Switch_GetSwapInterval(), fAvg[ 0 ], fP99[ 0 ], fMax[ 0 ], uiSlow, fBudget, fAvg[ 1 ], fP99[ 1 ], fMax[ 1 ],
	                      fAvg[ 2 ], fP99[ 2 ], fMax[ 2 ], fAvg[ 3 ], fP99[ 3 ], fMax[ 3 ], fAvg[ 4 ], fP99[ 4 ], fMax[ 4 ] );

	Switch_LogDiagnostic( "dkbench", "backend draw calls %.2f ms a frame (%u draws in the last frame)\n", armTicksToNs( t.uiDrawTicks ) / 1e6 / t.uiCount, d.oStats.uiDraws );
	t.uiDrawTicks = 0;
	Toshi::TOrderTable::LogBench( t.uiCount );

	if ( d.uiGpuPassFrames )
	{
		TCHAR szLine[ 2048 ];
		TINT  iLen = 0;

		for ( DKGPUPASS& rPass : d.aGpuPasses )
		{
			if ( !rPass.szName ) break;
			if ( iLen < TINT( sizeof( szLine ) ) )
				iLen += snprintf( szLine + iLen, sizeof( szLine ) - iLen, "%s %.3f (x%.1f, %.0fk vtx); ", rPass.szName, rPass.uiNs / 1e6 / d.uiGpuPassFrames,
				                  rPass.uiCount / TFLOAT( d.uiGpuPassFrames ), rPass.uiVertices / 1e3 / d.uiGpuPassFrames );
			rPass = DKGPUPASS();
		}

		Switch_LogDiagnostic( "gpupass", "%u frames, GPU ms a frame since the previous mark (marks a frame): %s\n", d.uiGpuPassFrames, szLine );
		d.uiGpuPassFrames = 0;
	}

	if ( d.oOptions.bClocks ) DKLogClocks( "bench window" );

	Switch_FrameReport();

	t.uiCount = 0;
}

//-----------------------------------------------------------------------------
// TRenderGLInterface on deko3d
//-----------------------------------------------------------------------------
void TRenderGLInterface::CreateDeviceObjects()
{
	s_pDK = new DKSTATE();
	m_pDK = s_pDK;
	DKSTATE& d = *s_pDK;

	DkDeviceMaker oDeviceMaker;
	dkDeviceMakerDefaults( &oDeviceMaker );
	oDeviceMaker.flags   = DkDeviceFlags_DepthMinusOneToOne | DkDeviceFlags_OriginLowerLeft;
	oDeviceMaker.cbDebug = DKDebugCallback;
	d.hDevice            = dkDeviceCreate( &oDeviceMaker );

	DKLoadOptions( d.oOptions );
	if ( d.oOptions.bClocks ) DKLogClocks( "start-up" );

#ifndef TOSHI_FINAL
	if ( d.oOptions.bBench )
	{
		TCHAR szPath[ 256 ];
		snprintf( szPath, sizeof( szPath ), "%s/deko3d-bench.csv", Switch_GetWriteRoot() );
		d.oTimings.iCsv = Switch_FileOpenAsync( szPath );
		static const TCHAR s_szHeader[] = "frame,frame_ms,cpu_record_ms,gpu_wait_ms,gpu_frame_ms,gpu_scene_ms,draws,barriers\n";
		Switch_FileAppendAsync( d.oTimings.iCsv, s_szHeader, sizeof( s_szHeader ) - 1 );
	}
#endif

	DkQueueMaker oQueueMaker;
	dkQueueMakerDefaults( &oQueueMaker, d.hDevice );
	oQueueMaker.flags             = DkQueueFlags_Graphics | DkQueueFlags_MediumPrio | ( d.oOptions.bZcull ? DkQueueFlags_EnableZcull : DkQueueFlags_DisableZcull );
	oQueueMaker.commandMemorySize = 0x40000;
	oQueueMaker.flushThreshold    = 0x8000;
	d.hQueue                      = dkQueueCreate( &oQueueMaker );

	d.oImageHeaps.Init( d.hDevice, DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image, DK_IMAGE_HEAP_SIZE, "image" );
	d.oBufferHeaps.Init( d.hDevice, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached, DK_BUFFER_HEAP_SIZE, "buffer" );

	// Every shader at once: the code block is small and nothing compiles at run time
	{
		TUINT32 uiCodeSize = DK_SHADER_CODE_UNUSABLE_SIZE;

		for ( TUINT32 i = 0; i < DK_NUM_SHADER_BLOBS; i++ )
			uiCodeSize += DKAlignUp( s_aDkShaders[ i ].uiVertexSize, DK_SHADER_CODE_ALIGNMENT ) + DKAlignUp( s_aDkShaders[ i ].uiFragmentSize, DK_SHADER_CODE_ALIGNMENT );

		DkMemBlockMaker oMaker;
		dkMemBlockMakerDefaults( &oMaker, d.hDevice, DKAlignUp( uiCodeSize, DK_MEMBLOCK_ALIGNMENT ) );
		oMaker.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code;
		d.hCodeMem   = dkMemBlockCreate( &oMaker );

		TUINT8* pCode    = TSTATICCAST( TUINT8, dkMemBlockGetCpuAddr( d.hCodeMem ) );
		TUINT32 uiOffset = 0;

		auto fnLoad = [ & ]( DkShader& a_rShader, const unsigned char* a_pData, TUINT32 a_uiSize ) {
			TUtil::MemCopy( pCode + uiOffset, a_pData, a_uiSize );
			DkShaderMaker oShaderMaker;
			dkShaderMakerDefaults( &oShaderMaker, d.hCodeMem, uiOffset );
			dkShaderInitialize( &a_rShader, &oShaderMaker );
			uiOffset += DKAlignUp( a_uiSize, DK_SHADER_CODE_ALIGNMENT );
			TASSERT( dkShaderIsValid( &a_rShader ) );
		};

		for ( TUINT32 i = 0; i < DK_NUM_SHADER_BLOBS; i++ )
		{
			fnLoad( d.aShaders[ i ][ 0 ], s_aDkShaders[ i ].pVertex, s_aDkShaders[ i ].uiVertexSize );
			fnLoad( d.aShaders[ i ][ 1 ], s_aDkShaders[ i ].pFragment, s_aDkShaders[ i ].uiFragmentSize );
		}
	}

	// Image descriptors, sampler descriptors, timestamps
	{
		const TUINT32 uiSamplers   = DKAlignUp( DK_NUM_SAMPLERS * sizeof( DkSamplerDescriptor ), 0x100 );
		const TUINT32 uiImages     = DK_MAX_IMAGES * sizeof( DkImageDescriptor );
		const TUINT32 uiTimestamps = DK_FRAMES * DK_TIMESTAMP_STRIDE;

		DkMemBlockMaker oMaker;
		dkMemBlockMakerDefaults( &oMaker, d.hDevice, DKAlignUp( uiImages + uiSamplers + uiTimestamps + DK_PACING_SIZE, DK_MEMBLOCK_ALIGNMENT ) );
		oMaker.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
		d.hDataMem   = dkMemBlockCreate( &oMaker );
		d.pDataCpu   = TSTATICCAST( TUINT8, dkMemBlockGetCpuAddr( d.hDataMem ) );
		TUtil::MemClear( d.pDataCpu, uiImages + uiSamplers + uiTimestamps + DK_PACING_SIZE );

		d.uiImageDescriptors   = dkMemBlockGetGpuAddr( d.hDataMem );
		d.uiSamplerDescriptors = d.uiImageDescriptors + uiImages;
		d.uiTimestamps         = d.uiSamplerDescriptors + uiSamplers;
		d.uiPacingReport       = d.uiTimestamps + uiTimestamps;
		Switch_FrameSetGpuSerial( d.pDataCpu + uiImages + uiSamplers + uiTimestamps );
		Switch_FrameSetGpuTimes( d.pDataCpu + uiImages + uiSamplers + uiTimestamps + 16, DK_PACING_FRAMES );

		DkSamplerDescriptor* pSamplers = TREINTERPRETCAST( DkSamplerDescriptor*, d.pDataCpu + uiImages );

		for ( TUINT32 i = 0; i < DK_NUM_SAMPLERS; i++ )
			DKMakeSampler( i, 1, pSamplers[ i ] );
	}

	DkCmdBufMaker oCmdMaker;
	dkCmdBufMakerDefaults( &oCmdMaker, d.hDevice );
	oCmdMaker.cbAddMem = DKCmdAddMem;
	d.hCmd             = dkCmdBufCreate( &oCmdMaker );

	for ( DKFRAME& rFrame : d.aFrames )
		DKAddRingChunk( rFrame, DK_RING_CHUNK );

	d.aTextures.emplace_back(); // 0: black, see below
	d.aBuffers.emplace_back();  // 0: none
	d.aPrograms.emplace_back(); // 0: none

	DKBeginFrameSlot();

	// Texture 0 samples (0, 0, 0, 1), like an unbound texture in GL
	{
		const TUINT8 aBlack[ 4 ] = { 0, 0, 0, 255 };
		DKTEXTURE&   rBlack      = d.aTextures[ 0 ];
		DKInitImage( rBlack.oImage, rBlack.oAlloc, 1, 1, 1, DkImageFormat_RGBA8_Unorm, 0, 0, 1 );
		rBlack.bUsed    = TTRUE;
		rBlack.uiWidth  = rBlack.uiHeight = rBlack.uiLevels = 1;
		DKWriteImageDescriptor( 0, &rBlack.oImage );
		DKUploadLevel( 0, 0, aBlack, 4 );
	}

	m_bS3TCSupported = TTRUE;
	m_iMaxSamples    = 8;
	m_iMaxAnisotropy = 16;

	TINFO( "deko3d: %u shader programs, %d MSAA samples, %dx anisotropy\n", DK_NUM_SHADER_BLOBS, m_iMaxSamples, m_iMaxAnisotropy );

	m_pConstantBufferData = TSTATICCAST( TUINT8, TMalloc( CONSTANT_BUFFER_SIZE ) );
	TUtil::MemClear( m_pConstantBufferData, CONSTANT_BUFFER_SIZE );

	m_pStripBatchIndices = TSTATICCAST( TUINT32, TMalloc( STRIP_BATCH_MAX_INDICES * sizeof( TUINT32 ) ) );
	m_uiStripBatchCount  = 0;

	m_uiFixedFunctionProgram = CompileProgram( s_szFixedFunctionShader );

	InvalidateStateCache();
}

void TRenderGLInterface::DestroyDeviceObjects()
{
	if ( !s_pDK )
		return;

	DKSTATE& d = *s_pDK;

	DestroyProgram( m_uiFixedFunctionProgram );
	m_uiFixedFunctionProgram = 0;

	DKSubmit();
	dkQueueWaitIdle( d.hQueue );

	Switch_LogFlush();

	DKDestroySwapchain();
	d.oImageHeaps.Destroy();
	d.oBufferHeaps.Destroy();

	for ( DKFRAME& rFrame : d.aFrames )
		for ( DKRINGCHUNK& rChunk : rFrame.aChunks )
			dkMemBlockDestroy( rChunk.hMem );

	dkCmdBufDestroy( d.hCmd );
	dkQueueDestroy( d.hQueue );
	dkMemBlockDestroy( d.hDataMem );
	dkMemBlockDestroy( d.hCodeMem );
	dkDeviceDestroy( d.hDevice );

	delete s_pDK;
	s_pDK = TNULL;
	m_pDK = TNULL;

	if ( m_pStripBatchIndices )
	{
		TFree( m_pStripBatchIndices );
		m_pStripBatchIndices = TNULL;
	}

	if ( m_pConstantBufferData )
	{
		TFree( m_pConstantBufferData );
		m_pConstantBufferData = TNULL;
	}
}

void TRenderGLInterface::BuildAdapterDatabase()
{
	auto pAdapter = new TGLAdapter();
	pAdapter->SetAdapterIndex( 0 );
	pAdapter->SetDriver( "deko3d" );
	pAdapter->SetDescription( "NVIDIA Tegra X1 (deko3d)" );
	pAdapter->EnumerateOutputs( this );

	GetAdapterList()->InsertTail( pAdapter );
}

void TRenderGLInterface::OnInitializationFailureDevice()
{
	TERROR( "Failed to initialise deko3d\n" );
}

TBOOL TRenderGLInterface::ResizeBackBuffer()
{
	DKSTATE& d = *s_pDK;

	if ( d.hSwapchain && d.uiSwapWidth == m_uiBackBufferWidth && d.uiSwapHeight == m_uiBackBufferHeight )
		return TTRUE;

	// Docked or handheld: everything in flight finishes with the old images
	if ( d.hSwapchain )
	{
		DKDrain();
		DKDestroySwapchain();
	}

	d.iSwapSlot    = -1;
	d.bTargetBound = TFALSE;

	const TBOOL bResult = DKCreateSwapchain( m_uiBackBufferWidth, m_uiBackBufferHeight );
	InvalidateStateCache();
	return bResult;
}

//-----------------------------------------------------------------------------
// GPU completion as the CPU sees it: a thread waits for each presented frame's fence and notes when it signalled
//-----------------------------------------------------------------------------
struct DKFENCEWATCH
{
	TUINT32 uiSerial;
	DkFence oFence;
};

static DKFENCEWATCH s_aFenceWatch[ 16 ];
static TUINT32      s_uiFenceWatchHead, s_uiFenceWatchTail;
static Mutex        s_oFenceWatchMutex;
static CondVar      s_oFenceWatchCond;
static Thread       s_oFenceWatchThread;
static TBOOL        s_bFenceWatch;

static void DKFenceWatchThread( void* )
{
	for ( ;; )
	{
		mutexLock( &s_oFenceWatchMutex );
		while ( s_uiFenceWatchTail == s_uiFenceWatchHead )
			condvarWait( &s_oFenceWatchCond, &s_oFenceWatchMutex );
		DKFENCEWATCH oWatch = s_aFenceWatch[ s_uiFenceWatchTail % 16 ];
		s_uiFenceWatchTail++;
		mutexUnlock( &s_oFenceWatchMutex );

		if ( dkFenceWait( &oWatch.oFence, 200000000 ) == DkResult_Success )
			Switch_FrameGpuDone( oWatch.uiSerial, armGetSystemTick() );
	}
}

static void DKFenceWatch( TUINT32 a_uiSerial, const DkFence& a_rFence )
{
	if ( !s_bFenceWatch )
	{
		s_bFenceWatch = TTRUE;
		// Priority 0x21 (it only wakes when a fence signals), core 2
		if ( R_SUCCEEDED( threadCreate( &s_oFenceWatchThread, DKFenceWatchThread, TNULL, TNULL, 0x4000, 0x21, 2 ) ) )
			threadStart( &s_oFenceWatchThread );
	}

	mutexLock( &s_oFenceWatchMutex );
	if ( s_uiFenceWatchHead - s_uiFenceWatchTail < 16 )
	{
		s_aFenceWatch[ s_uiFenceWatchHead % 16 ] = { a_uiSerial, a_rFence };
		s_uiFenceWatchHead++;
		condvarWakeOne( &s_oFenceWatchCond );
	}
	mutexUnlock( &s_oFenceWatchMutex );
}

// The back buffer of the frame: acquired at the first draw or clear that needs it
static void DKAcquireBackBuffer()
{
	DKSTATE& d = *s_pDK;

	if ( d.iSwapSlot < 0 )
	{
		Switch_FrameMark( SWITCH_FRAME_RECORD );

		// The acquire puts a wait for the display to release the image into the queue, ahead of every command list
		// submitted after it: what the frame recorded so far (the scene, in its own target) goes to the GPU first, so
		// it is drawn while the image is still on screen. Not while the sky is captured (capturing is recording)
		if ( d.oOptions.bLateAcquire && !d.bSkyCapturing )
			DKSubmit();

		d.iSwapSlot = dkQueueAcquireImage( d.hQueue, d.hSwapchain );
		Switch_FrameMark( SWITCH_FRAME_ACQUIRE );
	}
}

void TRenderGLInterface::DKBindBackBuffer()
{
	DKAcquireBackBuffer();
	DKBindTarget( &m_pDK->aSwapImages[ m_pDK->iSwapSlot ], &m_pDK->oBackDepth, 0 );
}

TBOOL TRenderGLInterface::BeginScene()
{
	TASSERT( !IsInScene() );

	if ( TRenderInterface::BeginScene() )
	{
		DKSTATE& d = *s_pDK;
		Switch_FrameMark( SWITCH_FRAME_LOGIC );

		// GPU time of the frame: the first and the last command of it
		dkCmdBufReportCounter( d.hCmd, DkCounter_Timestamp, d.uiTimestamps + d.uiFrame * DK_TIMESTAMP_STRIDE );
		dkCmdBufReportCounter( d.hCmd, DkCounter_Timestamp, d.uiPacingReport + 16 + ( d.uiSerial % DK_PACING_FRAMES ) * 32 );
		d.bSceneStamped              = TFALSE;
		d.oTimings.uiBeginSceneTick  = armGetSystemTick();
		d.uiVerticesAtMark           = d.uiVertices;

		s_bDKTrace    = s_pDK->oOptions.bReadback && ( s_pDK->oStats.uiFrames + 1 ) % 600 == 0;
		s_iDKTraceLen = 0;
		s_szDKTrace[ 0 ] = 0;

		// The back buffer is acquired when something first draws into it: with a scene target (the Enhanced preset's
		// MSAA) that is the resolve at the end of the scene (lateacquire=0: at the start of the frame, as before)
		if ( !d.oOptions.bLateAcquire )
			DKBindBackBuffer();
		ResetStateCache();
		SetViewport( 0, 0, m_uiBackBufferWidth, m_uiBackBufferHeight );

		UpdateColourSettings();

		m_bInScene = TTRUE;
		m_BeginSceneEmitter.Throw( 0 );
	}

	return TTRUE;
}

TBOOL TRenderGLInterface::EndScene()
{
	TASSERT( IsInScene() );

	if ( IsInScene() )
	{
		m_EndSceneEmitter.Throw( TNULL );

		if ( m_pPendingCapture )
		{
			m_pPendingCapture->CaptureBackBuffer( m_uiBackBufferWidth, m_uiBackBufferHeight );
			m_pPendingCapture = TNULL;
		}

		// Debug: what the GPU wrote to the image about to be presented, to tell a rendering fault from a display one
		if ( s_pDK->oOptions.bReadback && ( s_pDK->oStats.uiFrames + 1 ) % 600 == 0 )
		{
			static TUINT8* s_pPixels = TNULL;
			const TUINT32  uiW = s_pDK->uiSwapWidth, uiH = s_pDK->uiSwapHeight;

			if ( !s_pPixels ) s_pPixels = TSTATICCAST( TUINT8, TMalloc( uiW * uiH * 4 ) );

			if ( ReadBackBuffer( s_pPixels ) )
			{
				TCHAR szPixels[ 256 ] = {};
				TINT  iLen            = 0;

				for ( TUINT32 i = 1; i <= 4; i++ )
				{
					const TUINT8* p = s_pPixels + ( ( uiH * i / 5 ) * uiW + uiW * i / 5 ) * 4;
					iLen += snprintf( szPixels + iLen, sizeof( szPixels ) - iLen, " %02x%02x%02x", p[ 0 ], p[ 1 ], p[ 2 ] );
				}

				Switch_LogDiagnostic( "readback", "frame %llu, slot %d:%s\n", (unsigned long long)( s_pDK->oStats.uiFrames + 1 ), s_pDK->iSwapSlot, szPixels );
			}

			const DkViewport& v = s_pDK->oViewport;
			const DkScissor&  c = s_pDK->oScissor;
			Switch_LogDiagnostic( "readback", "ops%s; %u draws, viewport %.0f,%.0f %.0fx%.0f z %.2f-%.2f, scissor %u,%u %ux%u\n", s_szDKTrace, s_pDK->oStats.uiDraws,
			                      v.x, v.y, v.width, v.height, v.near, v.far, c.x, c.y, c.width, c.height );
			s_bDKTrace = TFALSE;
		}

		DKPresent();
		m_bInScene = TFALSE;
	}

	return TTRUE;
}

void TRenderGLInterface::DKPresent()
{
	DKSTATE& d      = *s_pDK;
	DKFRAME& rFrame = d.aFrames[ d.uiFrame ];

	DKFlushPending();
	DKAcquireBackBuffer();
	if ( !d.bSceneStamped ) // no scene target: the scene is the whole frame
		dkCmdBufReportCounter( d.hCmd, DkCounter_Timestamp, d.uiTimestamps + d.uiFrame * DK_TIMESTAMP_STRIDE + 16 );
	dkCmdBufReportCounter( d.hCmd, DkCounter_Timestamp, d.uiTimestamps + d.uiFrame * DK_TIMESTAMP_STRIDE + 32 );
	// The display tracking reads which frame the GPU finished last (TFramePacing_Switch.cpp)
	dkCmdBufReportCounter( d.hCmd, DkCounter_Timestamp, d.uiPacingReport + 16 + ( d.uiSerial % DK_PACING_FRAMES ) * 32 + 16 );
	dkCmdBufReportValue( d.hCmd, TUINT32( d.uiSerial ), d.uiPacingReport );
	dkCmdBufSignalFence( d.hCmd, &rFrame.oFence, true );
	rFrame.bPending = TTRUE;
	Switch_FrameMark( SWITCH_FRAME_RECORD );
	DKSubmit();
#ifndef TOSHI_FINAL
	const TUINT64 uiSubmitTick = armGetSystemTick();
#endif
	Switch_FrameMark( SWITCH_FRAME_SUBMIT );
#ifndef TOSHI_FINAL
	if ( d.oOptions.bBench ) DKFenceWatch( TUINT32( d.uiSerial ), rFrame.oFence );
#endif
	Switch_FrameBeforePresent();
	dkQueuePresentImage( d.hQueue, d.hSwapchain, d.iSwapSlot );
	Switch_FrameMark( SWITCH_FRAME_PRESENT );
	Switch_FramePresented( TUINT32( d.uiSerial ), d.oStats.uiGpuFrameNs / 1e6f, d.oStats.uiDraws, TUINT32( d.oStats.uiUploadBytes >> 10 ) );
	d.iSwapSlot    = -1;
	d.bTargetBound = TFALSE;

	if ( const int iInterval = Switch_TakeSwapIntervalChange() )
	{
		dkSwapchainSetSwapInterval( d.hSwapchain, iInterval );
		Switch_LogDiagnostic( "display", "Swap interval %d\n", iInterval );
	}

	d.oStats.uiFrames++;
	d.oLastStats = d.oStats;
#ifndef TOSHI_FINAL
	DKRecordTimings( uiSubmitTick );

	// Every 10 seconds at 60 FPS: what the renderer did in the last frame
	if ( d.oStats.uiFrames % 600 == 0 )
		LogStats( "periodic" );
#endif

	d.oStats.uiDraws = d.oStats.uiPrograms = d.oStats.uiTextureBinds = d.oStats.uiStateBinds = 0;
	d.oStats.uiConstantUploads = d.oStats.uiConstantBytes = d.oStats.uiSubmits = d.oStats.uiBarriers = 0;
	d.oStats.uiRenames = d.oStats.uiUploads = 0;
	d.oStats.uiUploadBytes = 0;

	d.uiSerial++;
	d.uiFrame = ( d.uiFrame + 1 ) % DK_FRAMES;
	Switch_FrameMark( SWITCH_FRAME_STATS );
	DKBeginFrameSlot();
	Switch_FrameMark( SWITCH_FRAME_FENCE );
	InvalidateStateCache();
}

TBOOL TRenderGLInterface::ReadBackBuffer( TUINT8* a_pPixels )
{
	DKSTATE& d = *s_pDK;

	if ( !d.hSwapchain )
		return TFALSE;

	DKAcquireBackBuffer();

	const TUINT32 uiSize = d.uiSwapWidth * d.uiSwapHeight * 4;
	DkGpuAddr     uiGpu;
	const TUINT8* pCpu = TSTATICCAST( const TUINT8, DKRingAlloc( uiSize, 0x100, uiGpu ) );

	if ( !pCpu )
		return TFALSE;

	DkImageView oView;
	dkImageViewDefaults( &oView, &d.aSwapImages[ d.iSwapSlot ] );
	const DkImageRect oRect = { 0, 0, 0, d.uiSwapWidth, d.uiSwapHeight, 1 };
	const DkCopyBuf   oDst  = { uiGpu, 0, 0 };

	DKBarrier( DkBarrier_Full, 0 );
	dkCmdBufCopyImageToBuffer( d.hCmd, &oView, &oRect, &oDst, 0 );
	DKBarrier( DkBarrier_Full, 0 );

	// Rows are stored bottom first in the lower left origin, like glReadPixels returns them
	DKSubmit();
	dkQueueWaitIdle( d.hQueue );
	TUtil::MemCopy( a_pPixels, pCpu, uiSize );
	InvalidateStateCache();
	return TTRUE;
}

void TRenderGLInterface::LogStats( const TCHAR* a_szTag )
{
	DKSTATE&       d = *s_pDK;
	const DKSTATS& s = d.oLastStats;

	Switch_LogDiagnostic( "dkstats", "%s frame %llu: GPU %.2f ms (scene %.2f), %u draws, %u programs, %u texture binds, %u state binds, %u constant uploads (%u KiB), %u submits, %u barriers, %u renames, %u uploads (%llu KiB), ring peak %llu KiB, images %llu/%llu MiB, buffers %llu/%llu MiB, sky deferred %u, ended early %u, split %u\n",
	                      a_szTag, (unsigned long long)s.uiFrames, s.uiGpuFrameNs / 1000000.0, s.uiGpuSceneNs / 1000000.0, s.uiDraws, s.uiPrograms, s.uiTextureBinds, s.uiStateBinds, s.uiConstantUploads, s.uiConstantBytes >> 10,
	                      s.uiSubmits, s.uiBarriers, s.uiRenames, s.uiUploads, (unsigned long long)( s.uiUploadBytes >> 10 ), (unsigned long long)( s.uiRingPeak >> 10 ),
	                      (unsigned long long)( d.oImageHeaps.GetUsed() >> 20 ), (unsigned long long)( d.oImageHeaps.GetReserved() >> 20 ),
	                      (unsigned long long)( d.oBufferHeaps.GetUsed() >> 20 ), (unsigned long long)( d.oBufferHeaps.GetReserved() >> 20 ), d.uiSkyDeferred, d.uiSkyEndedEarly, d.uiSkySplit );
}

//-----------------------------------------------------------------------------
// Programs
//-----------------------------------------------------------------------------
static TUINT64 DKHashSource( const TCHAR* a_szSource )
{
	TUINT64 uiHash = 0xcbf29ce484222325ull;

	for ( const TUINT8* p = TREINTERPRETCAST( const TUINT8*, a_szSource ); *p; p++ )
		uiHash = ( uiHash ^ *p ) * 0x100000001b3ull;

	return uiHash;
}

// The names defined by a list of "#define NAME\n" lines, sorted, so the order of the defines doesn't matter
static void DKDefineSet( const TCHAR* a_szDefines, TCHAR* a_szOut, TINT a_iSize )
{
	const TCHAR* aszNames[ 8 ];
	TINT         aiLengths[ 8 ];
	TINT         iCount = 0;

	for ( const TCHAR* p = a_szDefines ? a_szDefines : ""; *p && iCount < 8; )
	{
		while ( *p == ' ' || *p == '\n' || *p == '\r' || *p == '\t' ) p++;
		if ( strncmp( p, "#define", 7 ) != 0 ) break;
		p += 7;
		while ( *p == ' ' ) p++;

		aszNames[ iCount ] = p;
		while ( *p && *p != '\n' && *p != ' ' && *p != '\r' ) p++;
		aiLengths[ iCount ] = TINT( p - aszNames[ iCount ] );
		iCount++;

		while ( *p && *p != '\n' ) p++;
	}

	// Insertion sort, a handful of names
	for ( TINT i = 1; i < iCount; i++ )
		for ( TINT j = i; j > 0; j-- )
		{
			const TINT iCompare = strncmp( aszNames[ j - 1 ], aszNames[ j ], TMath::Max( aiLengths[ j - 1 ], aiLengths[ j ] ) );
			if ( iCompare <= 0 ) break;
			const TCHAR* szName = aszNames[ j - 1 ];
			aszNames[ j - 1 ]   = aszNames[ j ];
			aszNames[ j ]       = szName;
			const TINT iLength  = aiLengths[ j - 1 ];
			aiLengths[ j - 1 ]  = aiLengths[ j ];
			aiLengths[ j ]      = iLength;
		}

	TINT iOut = 0;
	a_szOut[ 0 ] = '\0';

	for ( TINT i = 0; i < iCount && iOut + aiLengths[ i ] + 2 < a_iSize; i++ )
	{
		TUtil::MemCopy( a_szOut + iOut, aszNames[ i ], aiLengths[ i ] );
		iOut += aiLengths[ i ];
		a_szOut[ iOut++ ] = ' ';
		a_szOut[ iOut ]   = '\0';
	}
}

static TINT DKFindShaderBlob( TUINT64 a_uiHash, const TCHAR* a_szDefines )
{
	TCHAR szWanted[ 128 ];
	DKDefineSet( a_szDefines, szWanted, sizeof( szWanted ) );

	for ( TUINT32 i = 0; i < DK_NUM_SHADER_BLOBS; i++ )
	{
		if ( s_aDkShaders[ i ].uiHash != a_uiHash )
			continue;

		TCHAR szHave[ 128 ];
		DKDefineSet( s_aDkShaders[ i ].szDefines, szHave, sizeof( szHave ) );

		if ( strcmp( szHave, szWanted ) == 0 )
			return TINT( i );
	}

	return -1;
}

static GLuint DKCreateProgram( TUINT32 a_uiBlob )
{
	DKSTATE& d = *s_pDK;
	GLuint   uiId;

	if ( !d.aFreePrograms.empty() )
	{
		uiId = d.aFreePrograms.back();
		d.aFreePrograms.pop_back();
	}
	else
	{
		d.aPrograms.emplace_back();
		uiId = GLuint( d.aPrograms.size() - 1 );
	}

	DKPROGRAM& rProgram    = d.aPrograms[ uiId ];
	rProgram.bUsed         = TTRUE;
	rProgram.uiBlob        = a_uiBlob;
	rProgram.uiNoAlphaTest = 0;
	return uiId;
}

GLuint TRenderGLInterface::CompileProgram( const TCHAR* a_szSource, const TCHAR* a_szDefines )
{
	const TUINT64 uiHash = DKHashSource( a_szSource );
	const TINT    iBlob  = DKFindShaderBlob( uiHash, a_szDefines );

	if ( iBlob < 0 )
	{
		// The GLSL changed after nx/generated/dk_shaders.inc was made: run nx/tools/dk_shaders.py
		TERROR( "deko3d: no DKSH for the program %016llX with defines \"%s\", nx/generated/dk_shaders.inc is out of date\n", (unsigned long long)uiHash, a_szDefines ? a_szDefines : "" );
		TASSERT( TFALSE );
		return 0;
	}

	const GLuint uiProgram = DKCreateProgram( iBlob );

	// The same program without the alpha test, for the draws with the test off
	TCHAR szDefines[ 128 ];
	TStringManager::String8Format( szDefines, sizeof( szDefines ), "%s#define NO_ALPHA_TEST\n", a_szDefines ? a_szDefines : "" );
	const TINT iNoAlphaTest = DKFindShaderBlob( uiHash, szDefines );

	if ( iNoAlphaTest >= 0 )
		s_pDK->aPrograms[ uiProgram ].uiNoAlphaTest = DKCreateProgram( iNoAlphaTest );

	return uiProgram;
}

void TRenderGLInterface::DestroyProgram( GLuint a_uiProgram )
{
	DKSTATE* d = s_pDK;

	if ( !d || a_uiProgram == 0 || a_uiProgram >= d->aPrograms.size() || !d->aPrograms[ a_uiProgram ].bUsed )
		return;

	// Programs are only code offsets in the shared code block, nothing waits for the GPU
	const GLuint uiNoAlphaTest = d->aPrograms[ a_uiProgram ].uiNoAlphaTest;

	if ( uiNoAlphaTest )
	{
		d->aPrograms[ uiNoAlphaTest ] = DKPROGRAM();
		d->aFreePrograms.push_back( uiNoAlphaTest );
	}

	d->aPrograms[ a_uiProgram ] = DKPROGRAM();
	d->aFreePrograms.push_back( a_uiProgram );
	Interface()->InvalidateStateCache();
}

static TUINT32 DKProgramBlockSize( GLuint a_uiProgram )
{
	const DKSTATE& d = *s_pDK;
	return ( a_uiProgram && a_uiProgram < d.aPrograms.size() && d.aPrograms[ a_uiProgram ].bUsed ) ? s_aDkShaders[ d.aPrograms[ a_uiProgram ].uiBlob ].uiBlockSize : 0;
}

void TRenderGLInterface::SetFixedFunctionShader()
{
	m_bFixedFunction              = TTRUE;
	m_uiCurrentProgram            = m_uiFixedFunctionProgram;
	m_uiCurrentNoAlphaTestProgram = m_uiFixedFunctionProgram ? s_pDK->aPrograms[ m_uiFixedFunctionProgram ].uiNoAlphaTest : 0;
	m_pCurrentLayout              = &ms_oFixedFunctionLayout;
}

void TRenderGLInterface::SetShaders( GLuint a_uiProgram, const TGLInputLayout* a_pInputLayout )
{
	m_bFixedFunction              = TFALSE;
	m_uiCurrentProgram            = a_uiProgram;
	m_uiCurrentNoAlphaTestProgram = ( a_uiProgram && a_uiProgram < s_pDK->aPrograms.size() ) ? s_pDK->aPrograms[ a_uiProgram ].uiNoAlphaTest : 0;
	m_pCurrentLayout              = a_pInputLayout;
}

// The result is the same with the program without the alpha test: the test is off or always passes
TBOOL TRenderGLInterface::CanSkipAlphaTest() const
{
	return !m_bAlphaTestEnable || m_eAlphaFunc == GL_ALWAYS;
}

//-----------------------------------------------------------------------------
// Textures
//-----------------------------------------------------------------------------
GLuint TRenderGLInterface::GetSamplerState( TEXTUREFILTER a_eMinFilter, TEXTUREFILTER a_eMagFilter, TEXTUREFILTER a_eMipFilter, ADDRESSINGMODE a_eAddressU, ADDRESSINGMODE a_eAddressV )
{
	return DKSamplerIndex( a_eMinFilter, a_eMagFilter, a_eMipFilter, a_eAddressU, a_eAddressV );
}

void TRenderGLInterface::SetAnisotropy( TINT a_iAnisotropy )
{
	a_iAnisotropy = TMath::Max( TMath::Min( a_iAnisotropy, m_iMaxAnisotropy ), 1 );

	if ( a_iAnisotropy == m_iAnisotropy )
		return;

	m_iAnisotropy = a_iAnisotropy;

	// The new descriptors are written in the command stream: draws already recorded keep the old ones
	DKSTATE& d = *s_pDK;

	for ( TUINT32 uiFirst = 0; uiFirst < DK_NUM_SAMPLERS; uiFirst += 64 )
	{
		const TUINT32       uiCount = TMath::Min( DK_NUM_SAMPLERS - uiFirst, 64u );
		DkSamplerDescriptor aDescriptors[ 64 ];

		for ( TUINT32 i = 0; i < uiCount; i++ )
			DKMakeSampler( uiFirst + i, m_iAnisotropy, aDescriptors[ i ] );

		dkCmdBufPushData( d.hCmd, d.uiSamplerDescriptors + uiFirst * sizeof( DkSamplerDescriptor ), aDescriptors, uiCount * sizeof( DkSamplerDescriptor ) );
	}

	d.uiPendingInvalidate |= DkInvalidateFlags_Descriptors;
	Switch_LogDiagnostic( "graphics", "deko3d anisotropy %dx\n", m_iAnisotropy );
}

GLuint TRenderGLInterface::CreateTexture( TUINT32 a_uiWidth, TUINT32 a_uiHeight, const void* a_pSrcData, TUINT8 a_uiFlags )
{
	return DKCreateRGBATexture( a_uiWidth, a_uiHeight, TSTATICCAST( const TUINT8, a_pSrcData ), HASANYFLAG( a_uiFlags, TEXTUREFLAGS_GENERATEMIPMAPS ) );
}

void TRenderGLInterface::UpdateTexture( GLuint a_uiTexture, TUINT32 a_uiWidth, TUINT32 a_uiHeight, const void* a_pSrcData )
{
	DKSTATE& d = *s_pDK;

	if ( a_uiTexture == 0 || a_uiTexture >= d.aTextures.size() || !d.aTextures[ a_uiTexture ].bUsed )
		return;

	DKBeforeTextureWrite( a_uiTexture );

	// Level 0 only, like glTexSubImage2D
	DKUploadLevel( a_uiTexture, 0, a_pSrcData, a_uiWidth * a_uiHeight * 4 );
	DKAfterUploads();
}

void TRenderGLInterface::DestroyTexture( GLuint a_uiTexture )
{
	if ( a_uiTexture && s_pDK )
	{
		InvalidateShaderResource( a_uiTexture );
		DKDestroyTexture( a_uiTexture );
	}
}

// DDS: DXT1/3/5 stay compressed (the GPU reads BC1/2/3), other formats are expanded to RGBA8; every level of the
// file, or a box filtered chain for an uncompressed file with one level
static GLuint DKCreateDDSTexture( const void* a_pData, TUINT32 a_uiDataSize, TGLTextureInfo* a_pInfo )
{
	if ( a_uiDataSize < sizeof( DDSHEADER ) )
		return 0;

	const DDSHEADER& rHeader = *TSTATICCAST( const DDSHEADER, a_pData );
	const TUINT8*    pData   = TSTATICCAST( const TUINT8, a_pData ) + sizeof( DDSHEADER );
	const TUINT8*    pEnd    = TSTATICCAST( const TUINT8, a_pData ) + a_uiDataSize;

	const DDSPIXELFORMAT& rFormat   = rHeader.oPixelFormat;
	const TUINT32         uiMipMaps = TMath::Max( rHeader.uiMipMapCount, 1u );

	static constexpr TUINT32 DDPF_ALPHAPIXELS = 0x1;
	static constexpr TUINT32 DDPF_ALPHA       = 0x2;
	static constexpr TUINT32 DDPF_FOURCC      = 0x4;
	static constexpr TUINT32 DDPF_LUMINANCE   = 0x20000;

	GLenum        eCompressedFormat = 0;
	DkImageFormat eDkFormat         = DkImageFormat_RGBA8_Unorm;

	if ( rFormat.uiFlags & DDPF_FOURCC )
	{
		switch ( rFormat.uiFourCC )
		{
			case MakeFourCC( 'D', 'X', 'T', '1' ): eCompressedFormat = GL_COMPRESSED_RGBA_S3TC_DXT1_EXT; eDkFormat = DkImageFormat_RGBA_BC1; break;
			case MakeFourCC( 'D', 'X', 'T', '2' ):
			case MakeFourCC( 'D', 'X', 'T', '3' ): eCompressedFormat = GL_COMPRESSED_RGBA_S3TC_DXT3_EXT; eDkFormat = DkImageFormat_RGBA_BC2; break;
			case MakeFourCC( 'D', 'X', 'T', '4' ):
			case MakeFourCC( 'D', 'X', 'T', '5' ): eCompressedFormat = GL_COMPRESSED_RGBA_S3TC_DXT5_EXT; eDkFormat = DkImageFormat_RGBA_BC3; break;
			default:
				TERROR( "Unsupported DDS format 0x%08X\n", rFormat.uiFourCC );
				return 0;
		}
	}

	// The levels the file really has
	TUINT32 uiLevels = 0;
	{
		const TUINT8* p        = pData;
		TUINT32       uiWidth  = rHeader.uiWidth;
		TUINT32       uiHeight = rHeader.uiHeight;

		for ( TUINT32 i = 0; i < uiMipMaps; i++ )
		{
			const TUINT32 uiSize = eCompressedFormat ? ( ( uiWidth + 3 ) / 4 ) * ( ( uiHeight + 3 ) / 4 ) * ( eDkFormat == DkImageFormat_RGBA_BC1 ? 8 : 16 ) : uiWidth * uiHeight * ( rFormat.uiBitCount / 8 );
			const TUINT32 uiPixelSize = rFormat.uiBitCount / 8;

			if ( ( !eCompressedFormat && ( uiPixelSize == 0 || uiPixelSize > 4 ) ) || p + uiSize > pEnd )
				break;

			p += uiSize;
			uiLevels++;
			uiWidth  = TMath::Max( uiWidth >> 1, 1u );
			uiHeight = TMath::Max( uiHeight >> 1, 1u );
		}
	}

	if ( uiLevels == 0 )
		return 0;

	GLuint uiTexture = 0;

	if ( eCompressedFormat )
	{
		uiTexture = DKCreateTexture( rHeader.uiWidth, rHeader.uiHeight, uiLevels, eDkFormat );

		TUINT32 uiWidth  = rHeader.uiWidth;
		TUINT32 uiHeight = rHeader.uiHeight;

		for ( TUINT32 i = 0; uiTexture && i < uiLevels; i++ )
		{
			const TUINT32 uiSize = ( ( uiWidth + 3 ) / 4 ) * ( ( uiHeight + 3 ) / 4 ) * ( eDkFormat == DkImageFormat_RGBA_BC1 ? 8 : 16 );
			DKUploadLevel( uiTexture, i, pData, uiSize );
			pData += uiSize;
			uiWidth  = TMath::Max( uiWidth >> 1, 1u );
			uiHeight = TMath::Max( uiHeight >> 1, 1u );
		}
	}
	else
	{
		const TUINT32 uiPixelSize = rFormat.uiBitCount / 8;
		const TUINT32 uiAMask     = ( rFormat.uiFlags & ( DDPF_ALPHAPIXELS | DDPF_ALPHA ) ) ? rFormat.uiAMask : 0;
		const TBOOL   bGenerate   = uiLevels == 1 && ( rHeader.uiWidth > 1 || rHeader.uiHeight > 1 );

		TUINT8* pPixels = TSTATICCAST( TUINT8, TMalloc( rHeader.uiWidth * rHeader.uiHeight * 4 ) );

		auto fnExpand = [ & ]( TUINT32 a_uiWidth, TUINT32 a_uiHeight ) {
			for ( TUINT32 uiPixel = 0; uiPixel < a_uiWidth * a_uiHeight; uiPixel++ )
			{
				TUINT32 uiValue = 0;

				for ( TUINT32 uiByte = 0; uiByte < uiPixelSize; uiByte++ )
					uiValue |= TUINT32( pData[ uiPixel * uiPixelSize + uiByte ] ) << ( uiByte * 8 );

				TUINT8* pOut = pPixels + uiPixel * 4;

				if ( rFormat.uiFlags & DDPF_LUMINANCE )
				{
					pOut[ 0 ] = pOut[ 1 ] = pOut[ 2 ] = ExpandMaskedChannel( uiValue, rFormat.uiRMask );
				}
				else
				{
					pOut[ 0 ] = ExpandMaskedChannel( uiValue, rFormat.uiRMask );
					pOut[ 1 ] = ExpandMaskedChannel( uiValue, rFormat.uiGMask );
					pOut[ 2 ] = ExpandMaskedChannel( uiValue, rFormat.uiBMask );
				}

				pOut[ 3 ] = ExpandMaskedChannel( uiValue, uiAMask );
			}
		};

		if ( bGenerate )
		{
			fnExpand( rHeader.uiWidth, rHeader.uiHeight );
			uiTexture = DKCreateRGBATexture( rHeader.uiWidth, rHeader.uiHeight, pPixels, TTRUE );
			uiLevels  = DKFullMipCount( rHeader.uiWidth, rHeader.uiHeight );
		}
		else
		{
			uiTexture = DKCreateTexture( rHeader.uiWidth, rHeader.uiHeight, uiLevels, DkImageFormat_RGBA8_Unorm );

			TUINT32 uiWidth  = rHeader.uiWidth;
			TUINT32 uiHeight = rHeader.uiHeight;

			for ( TUINT32 i = 0; uiTexture && i < uiLevels; i++ )
			{
				fnExpand( uiWidth, uiHeight );
				DKUploadLevel( uiTexture, i, pPixels, uiWidth * uiHeight * 4 );
				pData += uiWidth * uiHeight * uiPixelSize;
				uiWidth  = TMath::Max( uiWidth >> 1, 1u );
				uiHeight = TMath::Max( uiHeight >> 1, 1u );
			}
		}

		TFree( pPixels );
	}

	DKAfterUploads();

	if ( a_pInfo )
	{
		a_pInfo->Width     = rHeader.uiWidth;
		a_pInfo->Height    = rHeader.uiHeight;
		a_pInfo->MipLevels = uiLevels;
		a_pInfo->Format    = eCompressedFormat ? eCompressedFormat : ( ( rFormat.uiFlags & DDPF_ALPHAPIXELS ) ? GL_RGBA8 : GL_RGB8 );
	}

	return uiTexture;
}

GLuint TRenderGLInterface::CreateTextureFromFileInMemory( const void* a_pData, TUINT32 a_uiDataSize, TGLTextureInfo* a_pInfo )
{
	GLuint uiTexture = 0;

	if ( a_uiDataSize >= 4 && TUtil::MemCompare( a_pData, "DDS ", 4 ) == 0 )
	{
		uiTexture = DKCreateDDSTexture( a_pData, a_uiDataSize, a_pInfo );
	}
	else
	{
		TUINT32 uiWidth = 0, uiHeight = 0;
		TBOOL   bHasAlpha = TFALSE;

		if ( TUINT8* pPixels = DecodeTGA( a_pData, a_uiDataSize, uiWidth, uiHeight, &bHasAlpha ) )
		{
			uiTexture = DKCreateRGBATexture( uiWidth, uiHeight, pPixels, TTRUE );
			TFree( pPixels );

			if ( a_pInfo )
			{
				a_pInfo->Width     = uiWidth;
				a_pInfo->Height    = uiHeight;
				a_pInfo->MipLevels = DKFullMipCount( uiWidth, uiHeight );
				a_pInfo->Format    = bHasAlpha ? GL_RGBA8 : GL_RGB8;
			}
		}
	}

	if ( !uiTexture )
		TERROR( "Unable to load a texture!\n" );

	return uiTexture;
}

void TRenderGLInterface::InvalidateShaderResource( GLuint a_uiTexture )
{
	for ( TUINT i = 0; i < NUM_TEXTURE_STAGES; i++ )
	{
		if ( m_auiCurrentTextures[ i ] == a_uiTexture )
			m_auiCurrentTextures[ i ] = 0;
	}
}

//-----------------------------------------------------------------------------
// Buffers
//-----------------------------------------------------------------------------
GLuint TRenderGLInterface::CreateBuffer( GLenum a_eTarget, TUINT32 a_uiDataSize, const void* a_pData, GLenum a_eUsage )
{
	DKSTATE& d = *s_pDK;
	GLuint   uiId;

	if ( !d.aFreeBuffers.empty() )
	{
		uiId = d.aFreeBuffers.back();
		d.aFreeBuffers.pop_back();
	}
	else
	{
		d.aBuffers.emplace_back();
		uiId = GLuint( d.aBuffers.size() - 1 );
	}

	DKBUFFER& rBuffer = d.aBuffers[ uiId ];
	rBuffer           = DKBUFFER();
	rBuffer.bUsed     = TTRUE;
	rBuffer.uiSize    = TMath::Max( a_uiDataSize, 4u );

	if ( !d.oBufferHeaps.Alloc( rBuffer.uiSize, 0x100, rBuffer.oAlloc ) )
	{
		rBuffer = DKBUFFER();
		d.aFreeBuffers.push_back( uiId );
		return 0;
	}

	if ( a_pData )
	{
		TUtil::MemCopy( d.oBufferHeaps.GetCpu( rBuffer.oAlloc ), a_pData, a_uiDataSize );
		rBuffer.uiWrittenHi = a_uiDataSize;
	}

	return uiId;
}

void TRenderGLInterface::UpdateBuffer( GLuint a_uiBuffer, GLenum a_eTarget, TUINT32 a_uiOffset, TUINT32 a_uiDataSize, const void* a_pData, TUINT32 a_uiDiscardSize )
{
	DKSTATE& d = *s_pDK;

	if ( a_uiBuffer == 0 || a_uiBuffer >= d.aBuffers.size() || !d.aBuffers[ a_uiBuffer ].bUsed )
		return;

	DKBUFFER& rBuffer = d.aBuffers[ a_uiBuffer ];

	if ( a_uiDiscardSize > rBuffer.uiSize || a_uiOffset + a_uiDataSize > rBuffer.uiSize )
	{
		// glBufferData with a new size
		const TUINT32 uiNewSize = TMath::Max( a_uiDiscardSize, a_uiOffset + a_uiDataSize );
		d.aDeferred.push_back( { d.uiSerial, 1, rBuffer.oAlloc, 0 } );
		rBuffer.oAlloc = DKALLOC();
		rBuffer.uiSize = uiNewSize;
		d.oBufferHeaps.Alloc( uiNewSize, 0x100, rBuffer.oAlloc );
		rBuffer.uiWrittenLo = rBuffer.uiWrittenHi = 0;
		rBuffer.uiLastUse   = 0;
	}

	const TBOOL bInUse    = rBuffer.uiLastUse > d.uiCompletedSerial;
	const TBOOL bOverlaps = a_uiOffset < rBuffer.uiWrittenHi && a_uiOffset + a_uiDataSize > rBuffer.uiWrittenLo;

	// The GPU may still read what this overwrites: the buffer moves to new memory (old copy freed when it's done)
	if ( bInUse && ( a_uiDiscardSize != 0 || bOverlaps ) )
	{
		DKALLOC oNew;

		if ( d.oBufferHeaps.Alloc( rBuffer.uiSize, 0x100, oNew ) )
		{
			// Keep the contents outside of the written range, unless it's all discarded
			if ( a_uiDiscardSize == 0 )
				TUtil::MemCopy( d.oBufferHeaps.GetCpu( oNew ), d.oBufferHeaps.GetCpu( rBuffer.oAlloc ), rBuffer.uiSize );

			d.aDeferred.push_back( { d.uiSerial, 1, rBuffer.oAlloc, 0 } );
			rBuffer.oAlloc = oNew;
			rBuffer.uiLastUse = 0;
			d.oStats.uiRenames++;

			if ( a_uiDiscardSize != 0 )
				rBuffer.uiWrittenLo = rBuffer.uiWrittenHi = 0;
		}
		else
		{
			// No memory for another copy: wait for the GPU instead
			DKDrain();
		}
	}
	else if ( a_uiDiscardSize != 0 )
	{
		rBuffer.uiWrittenLo = rBuffer.uiWrittenHi = 0;
	}

	TUtil::MemCopy( d.oBufferHeaps.GetCpu( rBuffer.oAlloc ) + a_uiOffset, a_pData, a_uiDataSize );

	if ( rBuffer.uiWrittenHi == rBuffer.uiWrittenLo )
	{
		rBuffer.uiWrittenLo = a_uiOffset;
		rBuffer.uiWrittenHi = a_uiOffset + a_uiDataSize;
	}
	else
	{
		rBuffer.uiWrittenLo = TMath::Min( rBuffer.uiWrittenLo, a_uiOffset );
		rBuffer.uiWrittenHi = TMath::Max( rBuffer.uiWrittenHi, a_uiOffset + a_uiDataSize );
	}
}

void TRenderGLInterface::DestroyBuffer( GLuint a_uiBuffer )
{
	DKSTATE* d = s_pDK;

	if ( !d || a_uiBuffer == 0 || a_uiBuffer >= d->aBuffers.size() || !d->aBuffers[ a_uiBuffer ].bUsed )
		return;

	DKBUFFER& rBuffer = d->aBuffers[ a_uiBuffer ];
	d->aDeferred.push_back( { d->uiSerial, 1, rBuffer.oAlloc, 0 } );
	rBuffer = DKBUFFER();

	// The id can be given to a new buffer right away: draws resolve ids to addresses when they're recorded
	d->aFreeBuffers.push_back( a_uiBuffer );
	InvalidateStateCache();
}

// Address and size of a buffer from a draw's point of view
static TBOOL DKResolveBuffer( GLuint a_uiBuffer, TUINT32 a_uiOffset, DkGpuAddr& a_ruiAddr, TUINT32& a_ruiSize )
{
	DKSTATE& d = *s_pDK;

	if ( a_uiBuffer == DK_RING_VERTEX_BUFFER )
	{
		a_ruiAddr = d.uiRingVertex + a_uiOffset;
		a_ruiSize = d.uiRingVertexSize - a_uiOffset;
		return TTRUE;
	}

	if ( a_uiBuffer == DK_RING_INDEX_BUFFER )
	{
		a_ruiAddr = d.uiRingIndex + a_uiOffset;
		a_ruiSize = d.uiRingIndexSize - a_uiOffset;
		return TTRUE;
	}

	if ( a_uiBuffer == 0 || a_uiBuffer >= d.aBuffers.size() || !d.aBuffers[ a_uiBuffer ].bUsed || a_uiOffset >= d.aBuffers[ a_uiBuffer ].uiSize )
		return TFALSE;

	DKBUFFER& rBuffer = d.aBuffers[ a_uiBuffer ];
	rBuffer.uiLastUse = d.uiSerial;
	a_ruiAddr         = d.oBufferHeaps.GetGpu( rBuffer.oAlloc ) + a_uiOffset;
	a_ruiSize         = rBuffer.uiSize - a_uiOffset;
	return TTRUE;
}

//-----------------------------------------------------------------------------
// States and draws
//-----------------------------------------------------------------------------
void TRenderGLInterface::BindDefaultVertexArray() {}
void TRenderGLInterface::ClearVertexArrays() {}
void TRenderGLInterface::SpecifyVertexAttributes( TUINT32& a_ruiAttributeMask ) {}
void TRenderGLInterface::BindCurrentVertexArray() {}
void TRenderGLInterface::ApplyDesiredState() {}
void TRenderGLInterface::UpdateRenderStates() {}

TUINT32 TRenderGLInterface::CopyToImmediateBuffer( GLuint a_uiBuffer, GLenum a_eTarget, TUINT32 a_uiBufferSize, TUINT32& a_rCurrentOffset, const void* a_pData, TUINT32 a_uiDataSize )
{
	return 0;
}

// The vertex attributes of a layout, converted once
struct DKLAYOUT
{
	const TGLInputLayout* pLayout;
	DkVtxAttribState      aAttributes[ TRenderGLInterface::MAX_VERTEX_ATTRIBUTES ];
	TUINT32               uiNumAttributes;
	TUINT32               uiStreamMask;
};

static std::vector<DKLAYOUT> s_aLayouts;

static const DKLAYOUT& DKGetLayout( const TGLInputLayout* a_pLayout )
{
	// Consecutive draws mostly share a layout (an index, the vector can grow)
	static TSIZE s_uiLast = 0;

	if ( s_uiLast < s_aLayouts.size() && s_aLayouts[ s_uiLast ].pLayout == a_pLayout )
		return s_aLayouts[ s_uiLast ];

	for ( TSIZE i = 0; i < s_aLayouts.size(); i++ )
	{
		if ( s_aLayouts[ i ].pLayout == a_pLayout )
		{
			s_uiLast = i;
			return s_aLayouts[ i ];
		}
	}

	s_uiLast = s_aLayouts.size();

	DKLAYOUT oLayout;
	TUtil::MemClear( &oLayout, sizeof( oLayout ) );
	oLayout.pLayout = a_pLayout;

	// Locations no attribute covers read a constant like GL's generic attribute
	for ( TUINT i = 0; i < TRenderGLInterface::MAX_VERTEX_ATTRIBUTES; i++ )
	{
		oLayout.aAttributes[ i ].isFixed = 1;
		oLayout.aAttributes[ i ].size    = DkVtxAttribSize_1x32;
		oLayout.aAttributes[ i ].type    = DkVtxAttribType_Float;
	}

	for ( TUINT i = 0; i < a_pLayout->uiNumAttributes; i++ )
	{
		const TGLVertexAttribute& rAttribute = a_pLayout->pAttributes[ i ];
		DkVtxAttribState&         rState     = oLayout.aAttributes[ rAttribute.uiLocation ];

		rState.bufferId = rAttribute.uiStream;
		rState.isFixed  = 0;
		rState.offset   = rAttribute.uiOffset;
		rState.isBgra   = 0;

		if ( rAttribute.eType == GL_UNSIGNED_BYTE )
		{
			TASSERT( rAttribute.uiNumComponents == 4 && rAttribute.bNormalized );
			rState.size = DkVtxAttribSize_4x8;
			rState.type = DkVtxAttribType_Unorm;
		}
		else
		{
			static const DkVtxAttribSize s_aSizes[] = { DkVtxAttribSize_1x32, DkVtxAttribSize_1x32, DkVtxAttribSize_2x32, DkVtxAttribSize_3x32, DkVtxAttribSize_4x32 };
			rState.size = s_aSizes[ rAttribute.uiNumComponents ];
			rState.type = DkVtxAttribType_Float;
		}

		oLayout.uiNumAttributes = TMath::Max( oLayout.uiNumAttributes, TUINT32( rAttribute.uiLocation + 1 ) );
		oLayout.uiStreamMask |= 1u << rAttribute.uiStream;
	}

	s_aLayouts.push_back( oLayout );
	return s_aLayouts.back();
}

// The half pixel offset of the viewport's size. It lives in the ring, so it's written again in every frame that uses it:
// an address from an earlier frame points to memory that later frames have reused
static void DKBindViewportConstants( TINT a_iWidth, TINT a_iHeight )
{
	DKSTATE& d = *s_pDK;

	if ( d.uiViewportConstantsSerial != d.uiSerial || a_iWidth != d.aViewportConstantsSize[ 0 ] || a_iHeight != d.aViewportConstantsSize[ 1 ] )
	{
		DkGpuAddr uiGpu;
		void*     pCpu = DKRingAlloc( 0x100, DK_UNIFORM_BUF_ALIGNMENT, uiGpu );

		if ( !pCpu )
			return;

		const TVector4 vHalfPixel( 1.0f / a_iWidth, -1.0f / a_iHeight, 0.0f, 0.0f );
		TUtil::MemCopy( pCpu, &vHalfPixel, sizeof( vHalfPixel ) );

		d.uiViewportConstants         = uiGpu;
		d.uiViewportConstantsSerial   = d.uiSerial;
		d.aViewportConstantsSize[ 0 ] = a_iWidth;
		d.aViewportConstantsSize[ 1 ] = a_iHeight;
	}

	dkCmdBufBindUniformBuffer( d.hCmd, DkStage_Vertex, 1, d.uiViewportConstants, 0x100 );
}

void TRenderGLInterface::DKFlushState()
{
	DKSTATE& d   = *s_pDK;
	DkCmdBuf hCmd = d.hCmd;
	DKFlushSceneClear();

	if ( !d.bTargetBound )
		DKBindBackBuffer();

	const TBOOL bAll = !m_bStateCacheValid;

	if ( bAll )
	{
		dkCmdBufBindImageDescriptorSet( hCmd, d.uiImageDescriptors, DK_MAX_IMAGES );
		dkCmdBufBindSamplerDescriptorSet( hCmd, d.uiSamplerDescriptors, DK_NUM_SAMPLERS );
		dkCmdBufSetPrimitiveRestart( hCmd, false, 0 );
		dkCmdBufSetViewports( hCmd, 0, &d.oViewport, 1 );

		DKBindViewportConstants( TINT( d.oViewport.width ), TINT( d.oViewport.height ) );

		d.uiAppliedProgram = ~0u;
		d.pAppliedLayout   = TNULL;
		TUtil::MemSet( d.auiAppliedStrides, 0xFF, sizeof( d.auiAppliedStrides ) );
		TUtil::MemSet( d.auiAppliedVertexAddr, 0xFF, sizeof( d.auiAppliedVertexAddr ) );
		d.uiAppliedIndexAddr = ~0ull;
		TUtil::MemSet( d.auiAppliedTextures, 0xFF, sizeof( d.auiAppliedTextures ) );
		d.bScissorDirty = TTRUE;

		m_uiUploadedConstantProgram = ~GLuint( 0 );
		m_bConstantBufferChanged    = TTRUE;
		m_bStateCacheValid          = TTRUE;
	}

	if ( d.uiPendingInvalidate )
	{
		// New descriptors only need the caches dropped; uploads also wait for the copy engine
		DKBarrier( d.bPendingWait ? DkBarrier_Full : DkBarrier_None, d.uiPendingInvalidate );
		d.uiPendingInvalidate = 0;
		d.bPendingWait        = TFALSE;
	}

	// Program
	const GLuint uiProgram = ( m_uiCurrentNoAlphaTestProgram && CanSkipAlphaTest() ) ? m_uiCurrentNoAlphaTestProgram : m_uiCurrentProgram;

	if ( uiProgram != d.uiAppliedProgram && uiProgram && uiProgram < d.aPrograms.size() )
	{
		const DKPROGRAM& rProgram    = d.aPrograms[ uiProgram ];
		const DkShader*  apShaders[] = { &d.aShaders[ rProgram.uiBlob ][ 0 ], &d.aShaders[ rProgram.uiBlob ][ 1 ] };
		dkCmdBufBindShaders( hCmd, DkStageFlag_GraphicsMask, apShaders, 2 );
		d.uiAppliedProgram = uiProgram;
		d.oStats.uiPrograms++;
	}

	// Vertex input
	if ( m_pCurrentLayout )
	{
		const DKLAYOUT& rLayout = DKGetLayout( m_pCurrentLayout );

		if ( m_pCurrentLayout != d.pAppliedLayout )
		{
			dkCmdBufBindVtxAttribState( hCmd, rLayout.aAttributes, rLayout.uiNumAttributes );
			d.pAppliedLayout = m_pCurrentLayout;
		}

		TBOOL bStrides = TFALSE;

		for ( TUINT i = 0; i < MAX_VERTEX_STREAMS; i++ )
			bStrides |= ( rLayout.uiStreamMask & ( 1u << i ) ) && m_auiCurrentStrides[ i ] != d.auiAppliedStrides[ i ];

		if ( bStrides )
		{
			DkVtxBufferState aBuffers[ MAX_VERTEX_STREAMS ];
			TUINT32          uiNumBuffers = 0;

			for ( TUINT i = 0; i < MAX_VERTEX_STREAMS; i++ )
			{
				aBuffers[ i ] = { ( rLayout.uiStreamMask & ( 1u << i ) ) ? m_auiCurrentStrides[ i ] : 0, 0 };
				d.auiAppliedStrides[ i ] = aBuffers[ i ].stride;

				if ( rLayout.uiStreamMask & ( 1u << i ) ) uiNumBuffers = i + 1;
			}

			dkCmdBufBindVtxBufferState( hCmd, aBuffers, uiNumBuffers );
		}

		for ( TUINT i = 0; i < MAX_VERTEX_STREAMS; i++ )
		{
			if ( !( rLayout.uiStreamMask & ( 1u << i ) ) )
				continue;

			DkGpuAddr uiAddr;
			TUINT32   uiSize;

			if ( !DKResolveBuffer( m_auiCurrentVertexBuffers[ i ], m_auiCurrentOffsets[ i ], uiAddr, uiSize ) )
			{
				uiAddr = 0;
				uiSize = 0;
			}

			if ( uiAddr != d.auiAppliedVertexAddr[ i ] || uiSize != d.auiAppliedVertexSize[ i ] )
			{
				dkCmdBufBindVtxBuffer( hCmd, i, uiAddr, uiSize );
				d.auiAppliedVertexAddr[ i ] = uiAddr;
				d.auiAppliedVertexSize[ i ] = uiSize;
			}
		}
	}

	// Textures (the fragment stage samples them, the vertex stage doesn't)
	{
		DkResHandle aHandles[ NUM_TEXTURE_STAGES ];
		TBOOL       bChanged = TFALSE;

		for ( TUINT i = 0; i < NUM_TEXTURE_STAGES; i++ )
		{
			TUINT32 uiTexture = m_auiCurrentTextures[ i ];

			if ( uiTexture >= d.aTextures.size() || !d.aTextures[ uiTexture ].bUsed )
				uiTexture = 0;

			d.aTextures[ uiTexture ].uiLastUse = d.uiSerial;
			aHandles[ i ] = dkMakeTextureHandle( uiTexture, m_auiCurrentSamplers[ i ] );
			bChanged |= aHandles[ i ] != d.auiAppliedTextures[ i ];
		}

		if ( s_bDKTrace )
		{
			const TUINT32     uiT = m_auiCurrentTextures[ 0 ] < d.aTextures.size() && d.aTextures[ m_auiCurrentTextures[ 0 ] ].bUsed ? m_auiCurrentTextures[ 0 ] : 0;
			const DKTEXTURE& rT  = d.aTextures[ uiT ];
			DKTRACE( " d%u:p%u,t%u/%u(%ux%u L%u f%d s%x)", d.oStats.uiDraws, m_uiCurrentProgram, m_auiCurrentTextures[ 0 ], uiT, rT.uiWidth, rT.uiHeight, rT.uiLevels, TINT( rT.eFormat ), TUINT( m_auiCurrentSamplers[ 0 ] ) );
		}

		if ( bChanged )
		{
			dkCmdBufBindTextures( hCmd, DkStage_Fragment, 0, aHandles, NUM_TEXTURE_STAGES );
			TUtil::MemCopy( d.auiAppliedTextures, aHandles, sizeof( aHandles ) );
			d.oStats.uiTextureBinds++;
		}
	}

	// Blending
	{
		const BLENDSTATE& rBlend  = m_oCurrentBlend;
		BLENDSTATE&       rABlend = m_oAppliedBlend;

		if ( bAll || rBlend.bBlendEnable != rABlend.bBlendEnable )
		{
			DkColorState oColour;
			dkColorStateDefaults( &oColour );
			oColour.blendEnableMask = rBlend.bBlendEnable ? 1 : 0;
			dkCmdBufBindColorState( hCmd, &oColour );
			d.oStats.uiStateBinds++;
		}

		if ( bAll || rBlend.SrcBlend != rABlend.SrcBlend || rBlend.DestBlend != rABlend.DestBlend || rBlend.SrcBlendAlpha != rABlend.SrcBlendAlpha ||
		     rBlend.DestBlendAlpha != rABlend.DestBlendAlpha || rBlend.BlendOp != rABlend.BlendOp || rBlend.BlendOpAlpha != rABlend.BlendOpAlpha )
		{
			DkBlendState oBlend;
			dkBlendStateDefaults( &oBlend );
			oBlend.colorBlendOp        = DKBlendOp( rBlend.BlendOp );
			oBlend.srcColorBlendFactor = DKBlendFactor( rBlend.SrcBlend );
			oBlend.dstColorBlendFactor = DKBlendFactor( rBlend.DestBlend );
			oBlend.alphaBlendOp        = DKBlendOp( rBlend.BlendOpAlpha );
			oBlend.srcAlphaBlendFactor = DKBlendFactor( rBlend.SrcBlendAlpha );
			oBlend.dstAlphaBlendFactor = DKBlendFactor( rBlend.DestBlendAlpha );
			dkCmdBufBindBlendState( hCmd, 0, &oBlend );
			d.oStats.uiStateBinds++;
		}

		if ( bAll || rBlend.bColorWrite != rABlend.bColorWrite || rBlend.bAlphaWrite != rABlend.bAlphaWrite )
		{
			DkColorWriteState oWrite;
			dkColorWriteStateDefaults( &oWrite );
			dkColorWriteStateSetMask( &oWrite, 0, ( rBlend.bColorWrite ? DkColorMask_RGB : 0 ) | ( rBlend.bAlphaWrite ? DkColorMask_A : 0 ) );
			dkCmdBufBindColorWriteState( hCmd, &oWrite );
			d.oStats.uiStateBinds++;
		}

		if ( bAll || rBlend.fBlendFactorAlpha != rABlend.fBlendFactorAlpha )
			dkCmdBufSetBlendConst( hCmd, 1.0f, 1.0f, 1.0f, rBlend.fBlendFactorAlpha );

		rABlend = rBlend;
	}

	// Depth and stencil
	{
		const DEPTHSTATE& rDepth  = m_oCurrentDepth;
		DEPTHSTATE&       rADepth = m_oAppliedDepth;

		if ( bAll || TUtil::MemCompare( &rDepth, &rADepth, sizeof( rDepth ) ) != 0 )
		{
			DkDepthStencilState oDepth;
			dkDepthStencilStateDefaults( &oDepth );
			oDepth.depthTestEnable   = rDepth.bDepthEnable;
			oDepth.depthWriteEnable  = rDepth.bDepthEnable && rDepth.bDepthWrite; // GL writes no depth with the test off
			oDepth.depthCompareOp    = DKCompareOp( rDepth.DepthFunc );
			oDepth.stencilTestEnable = rDepth.bStencilEnable;

			oDepth.stencilFrontFailOp = oDepth.stencilBackFailOp = DKStencilOp( rDepth.StencilFailOp );
			oDepth.stencilFrontDepthFailOp = oDepth.stencilBackDepthFailOp = DKStencilOp( rDepth.StencilDepthFailOp );
			oDepth.stencilFrontPassOp = oDepth.stencilBackPassOp = DKStencilOp( rDepth.StencilPassOp );
			oDepth.stencilFrontCompareOp = oDepth.stencilBackCompareOp = DKCompareOp( rDepth.StencilFunc );

			dkCmdBufBindDepthStencilState( hCmd, &oDepth );

			if ( rDepth.bStencilEnable )
				dkCmdBufSetStencil( hCmd, DkFace_FrontAndBack, rDepth.StencilMask, TUINT8( rDepth.uiStencilRef ), rDepth.StencilMask );

			d.oStats.uiStateBinds++;
		}

		rADepth = rDepth;
	}

	// Rasterizer
	{
		const RASTERIZERSTATE& rRasterizer  = m_oCurrentRasterizer;
		RASTERIZERSTATE&       rARasterizer = m_oAppliedRasterizer;
		const TBOOL            bBias        = rRasterizer.iDepthBias != 0 || rRasterizer.fSlopeScaledDepthBias != 0.0f;

		if ( bAll || rRasterizer.eCullMode != rARasterizer.eCullMode || bBias != ( rARasterizer.iDepthBias != 0 || rARasterizer.fSlopeScaledDepthBias != 0.0f ) )
		{
			DkRasterizerState oRasterizer;
			dkRasterizerStateDefaults( &oRasterizer );
			oRasterizer.cullMode            = rRasterizer.eCullMode == CULL_NONE ? DkFace_None : rRasterizer.eCullMode == CULL_FRONT ? DkFace_Front : DkFace_Back;
			oRasterizer.frontFace           = DkFrontFace_CW; // like D3D, as the GL renderer sets
			oRasterizer.depthBiasEnableMask = bBias ? DkPolygonFlag_All : 0;
			dkCmdBufBindRasterizerState( hCmd, &oRasterizer );
			d.oStats.uiStateBinds++;
		}

		// glPolygonOffset( slope, units ): Mesa and deko3d both double the units for the hardware
		if ( bAll || rRasterizer.iDepthBias != rARasterizer.iDepthBias || rRasterizer.fSlopeScaledDepthBias != rARasterizer.fSlopeScaledDepthBias )
			dkCmdBufSetDepthBias( hCmd, TFLOAT( rRasterizer.iDepthBias ), 0.0f, rRasterizer.fSlopeScaledDepthBias );

		if ( bAll || rRasterizer.bScissorEnable != rARasterizer.bScissorEnable )
			d.bScissorDirty = TTRUE;

		rARasterizer = rRasterizer;
	}

	if ( d.bScissorDirty )
	{
		static const DkScissor s_oNoScissor = { 0, 0, 16384, 16384 };
		dkCmdBufSetScissors( hCmd, 0, m_oCurrentRasterizer.bScissorEnable ? &d.oScissor : &s_oNoScissor, 1 );
		d.bScissorDirty = TFALSE;
	}
}

void TRenderGLInterface::FlushConstantBuffers()
{
	const TUINT32 uiLimit   = m_uiConstantUploadLimit;
	m_uiConstantUploadLimit = 0;

	if ( !m_bConstantBufferChanged && m_uiUploadedConstantProgram == m_uiCurrentProgram && uiLimit != 0 && uiLimit <= m_uiUploadedConstantSize )
		return;

	const TUINT32 uiSize       = DKProgramBlockSize( m_uiCurrentProgram );
	const TUINT32 uiUploadSize = ( uiLimit != 0 && uiLimit < uiSize ) ? uiLimit : uiSize;

	// A new program can reuse what's bound if it fits
	if ( !m_bConstantBufferChanged && uiUploadSize <= m_uiUploadedConstantSize )
	{
		m_uiUploadedConstantProgram = m_uiCurrentProgram;
		return;
	}

	if ( uiSize != 0 )
	{
		DKSTATE&  d = *s_pDK;
		DkGpuAddr uiGpu;
		void*     pCpu = DKRingAlloc( DKAlignUp( uiUploadSize, 0x100 ), DK_UNIFORM_BUF_ALIGNMENT, uiGpu );

		if ( !pCpu )
			return;

		TUtil::MemCopy( pCpu, m_pConstantBufferData, uiUploadSize );

		// The whole block is bound; what's past the upload isn't read by the draw (SetConstantUploadLimit)
		const TUINT32 uiBindSize = DKAlignUp( uiSize, 0x10 );
		dkCmdBufBindUniformBuffer( d.hCmd, DkStage_Vertex, 0, uiGpu, uiBindSize );
		dkCmdBufBindUniformBuffer( d.hCmd, DkStage_Fragment, 0, uiGpu, uiBindSize );

		m_bConstantBufferChanged    = TFALSE;
		m_uiUploadedConstantSize    = uiUploadSize;
		m_uiUploadedConstantProgram = m_uiCurrentProgram;
		d.oStats.uiConstantUploads++;
		d.oStats.uiConstantBytes += uiUploadSize;
	}
}

void TRenderGLInterface::PrepareDraw()
{
	DKSTATE& d = *s_pDK;

	// An opaque draw in the sky's capture (the night sky's stars: depth tested and written, no blending) ends the
	// capture before it: what was captured (the dome, drawn without depth writes) still waits for the far plane, and
	// the draw and anything after it are recorded where they are. The stars keep their depth, so the dome drawn later
	// at the far plane stays behind them as it was drawn under them; anything else is unchanged
	if ( d.bSkyCapturing && !d.bSkyNotDeferrable && d.oOptions.iSkyDefer == 1 && IsDrawOrderFree() && m_oCurrentBlend.bColorWrite &&
	     m_oCurrentBlend.bAlphaWrite )
	{
		d.uiSkyWords    = dkCmdBufEndCaptureCmds( d.hCmd );
		d.bSkyCapturing = TFALSE;
		d.bSkyPending   = d.uiSkyWords != 0;
		d.uiSkySplit++;
		if ( d.bSkyPending ) d.uiSkyDeferred++;

		// The capture held the state and viewport since it began: the GPU has not seen them
		dkCmdBufSetViewports( d.hCmd, 0, &d.oViewport, 1 );
		InvalidateStateCache();
		d.bScissorDirty = TTRUE;
	}

	// The sky waits only behind opaque draws that write all of colour and depth
	if ( d.bSkyPending && !( IsDrawOrderFree() && m_oCurrentBlend.bColorWrite && m_oCurrentBlend.bAlphaWrite ) )
		DKReplaySky();

	if ( m_bFixedFunction )
		UpdateFixedFunctionConstants();

	UpdateSamplerStates();
	DKFlushState();
	FlushConstantBuffers();

	if ( d.bSkyCapturing )
	{
		// A sky-like draw (depth tested with LEQUAL, nothing written to depth or stencil) goes to the far plane, where it
		// passes only over the cleared depth; anything else keeps its depth, and the capture is drawn where it was
		// recorded. Drawn first, the sky never hid anything: it wrote no depth and the opaque draws covered it
		const TBOOL bSkyLike = m_oCurrentDepth.bDepthEnable && !m_oCurrentDepth.bDepthWrite && !m_oCurrentDepth.bStencilEnable &&
		    m_oCurrentDepth.DepthFunc == GL_LEQUAL;

		if ( !bSkyLike && !d.bSkyNotDeferrable && d.oOptions.bBench )
		{
			// Which draw keeps the sky from waiting (a few reports, bench=1)
			static TUINT32 s_uiReports = 0;
			if ( s_uiReports++ < 8 )
				TINFO( "[sky] not deferred: a draw with depth %d write %d func 0x%x stencil %d, blend %d, frame %u\n", m_oCurrentDepth.bDepthEnable,
				       m_oCurrentDepth.bDepthWrite, TUINT32( m_oCurrentDepth.DepthFunc ), m_oCurrentDepth.bStencilEnable, m_oCurrentBlend.bBlendEnable, TUINT32( d.uiSerial ) );
		}
		if ( !bSkyLike ) d.bSkyNotDeferrable = TTRUE;

		DkViewport oViewport = d.oViewport;
		if ( bSkyLike ) oViewport.near = oViewport.far = 1.0f;
		dkCmdBufSetViewports( d.hCmd, 0, &oViewport, 1 );
	}
}

void TRenderGLInterface::BeginSkyCapture()
{
	DKSTATE& d = *s_pDK;
	if ( !d.oOptions.iSkyDefer || d.bSkyCapturing ) return;

	// Whatever waits is drawn first, so the capture holds the sky only
	DKFlushPending();
	if ( !d.bTargetBound ) DKBindBackBuffer();

	// Starting a capture clears the command buffer (deko3d's CmdBuf::beginCapture): what was recorded is submitted first
	DKSubmit();

	InvalidateStateCache();
	dkCmdBufBeginCaptureCmds( d.hCmd, s_auiSkyWords, TARRAYSIZE( s_auiSkyWords ) );
	d.bSkyCapturing     = TTRUE;
	d.bSkyNotDeferrable = TFALSE;
}

void TRenderGLInterface::EndSkyCapture()
{
	DKSTATE& d = *s_pDK;
	if ( !d.bSkyCapturing ) return;

	d.uiSkyWords    = dkCmdBufEndCaptureCmds( d.hCmd );
	d.bSkyCapturing = TFALSE;
	d.bSkyPending   = d.uiSkyWords != 0;

	// The GPU hasn't seen the captured state
	InvalidateStateCache();
	d.bScissorDirty = TTRUE;

	if ( d.bSkyNotDeferrable || d.oOptions.iSkyDefer == 2 )
		DKReplaySky();
	else if ( d.bSkyPending )
		d.uiSkyDeferred++;
}

static void DKAfterDraw()
{
	DKSTATE& d = *s_pDK;
	d.oStats.uiDraws++;

	// Let the GPU start on the frame while the rest is recorded (not while the sky is captured)
	if ( ++d.uiDrawsInList >= d.oOptions.uiDrawsPerSubmit && !d.bSkyCapturing )
		DKSubmit();
}

void TRenderGLInterface::DrawNonIndexed( GLenum a_eTopology, GLuint a_uiVertexBuffer, TUINT a_uiVertexCount, TUINT a_uiStride, TUINT a_uiStartVertex, TUINT a_uiOffset )
{
	const TUINT64 uiStart = s_pDK->oOptions.bBench ? armGetSystemTick() : 0;
	SetVertexBuffer( 0, a_uiVertexBuffer, a_uiStride, a_uiOffset );
	PrepareDraw();
	dkCmdBufDraw( s_pDK->hCmd, DKPrimitive( a_eTopology ), a_uiVertexCount, 1, a_uiStartVertex, 0 );
	s_pDK->uiVertices += a_uiVertexCount;
	DKAfterDraw();
	if ( uiStart ) s_pDK->oTimings.uiDrawTicks += armGetSystemTick() - uiStart;
}

static TBOOL DKBindIndexBuffer( GLuint a_uiIndexBuffer, TUINT a_uiOffset, GLenum a_eFormat )
{
	DKSTATE&  d = *s_pDK;
	DkGpuAddr uiAddr;
	TUINT32   uiSize;

	if ( !DKResolveBuffer( a_uiIndexBuffer, a_uiOffset, uiAddr, uiSize ) )
		return TFALSE;

	const DkIdxFormat eFormat = DKIndexFormat( a_eFormat );

	if ( uiAddr != d.uiAppliedIndexAddr || eFormat != d.eAppliedIndexFormat )
	{
		dkCmdBufBindIdxBuffer( d.hCmd, eFormat, uiAddr );
		d.uiAppliedIndexAddr  = uiAddr;
		d.eAppliedIndexFormat = eFormat;
	}

	return TTRUE;
}

void TRenderGLInterface::DrawIndexed( GLenum a_eTopology, TUINT a_uiIndexCount, GLuint a_uiIndexBuffer, TUINT a_uiIndexBufferOffset, GLenum a_eIndexFormat, GLuint a_uiVertexBuffer, TUINT a_uiStride, TUINT a_uiOffset )
{
	DrawIndexedInstanced( a_eTopology, a_uiIndexCount, a_uiIndexBuffer, a_uiIndexBufferOffset, a_eIndexFormat, a_uiVertexBuffer, a_uiStride, a_uiOffset, 1 );
}

void TRenderGLInterface::DrawIndexedInstanced( GLenum a_eTopology, TUINT a_uiIndexCount, GLuint a_uiIndexBuffer, TUINT a_uiIndexBufferOffset, GLenum a_eIndexFormat, GLuint a_uiVertexBuffer, TUINT a_uiStride, TUINT a_uiOffset, TUINT a_uiNumInstances )
{
	const TUINT64 uiStart = s_pDK->oOptions.bBench ? armGetSystemTick() : 0;
	SetVertexBuffer( 0, a_uiVertexBuffer, a_uiStride, a_uiOffset );
	SetIndexBuffer( a_uiIndexBuffer, a_eIndexFormat, a_uiIndexBufferOffset );
	PrepareDraw();

	if ( !DKBindIndexBuffer( a_uiIndexBuffer, a_uiIndexBufferOffset, a_eIndexFormat ) )
		return;

	dkCmdBufDrawIndexed( s_pDK->hCmd, DKPrimitive( a_eTopology ), a_uiIndexCount, a_uiNumInstances, 0, 0, 0 );
	s_pDK->uiVertices += TUINT64( a_uiIndexCount ) * a_uiNumInstances;
	DKAfterDraw();
	if ( uiStart ) s_pDK->oTimings.uiDrawTicks += armGetSystemTick() - uiStart;
}

void TRenderGLInterface::FlushStripBatch()
{
	if ( m_uiStripBatchCount == 0 )
		return;

	DKSTATE&      d       = *s_pDK;
	const TUINT32 uiCount = m_uiStripBatchCount;
	m_uiStripBatchCount   = 0;

	void* pIndices = DKRingAlloc( uiCount * sizeof( TUINT32 ), 0x10, d.uiRingIndex );

	if ( !pIndices )
		return;

	TUtil::MemCopy( pIndices, m_pStripBatchIndices, uiCount * sizeof( TUINT32 ) );
	d.uiRingIndexSize = uiCount * sizeof( TUINT32 );

	DrawIndexed( GL_TRIANGLE_STRIP, uiCount, DK_RING_INDEX_BUFFER, 0, GL_UNSIGNED_INT, m_uiStripBatchVertexBuffer, m_uiStripBatchStride, 0 );
}

void TRenderGLInterface::DrawNonIndexedImmediate( GLenum a_eTopology, const void* a_pVertices, TUINT a_uiVertexCount, TUINT a_uiStride )
{
	DKSTATE&      d      = *s_pDK;
	const TUINT32 uiSize = a_uiStride * a_uiVertexCount;
	void*         pCpu   = DKRingAlloc( uiSize, 0x10, d.uiRingVertex );

	if ( !pCpu )
		return;

	TUtil::MemCopy( pCpu, a_pVertices, uiSize );
	d.uiRingVertexSize = uiSize;

	DrawNonIndexed( a_eTopology, DK_RING_VERTEX_BUFFER, a_uiVertexCount, a_uiStride, 0, 0 );
}

void TRenderGLInterface::DrawImmediately( GLenum a_eTopology, TUINT a_uiIndexCount, const void* a_pIndices, GLenum a_eIndexFormat, const void* a_pVertices, TUINT a_uiStride, TUINT a_uiVertexCount )
{
	DKSTATE&      d            = *s_pDK;
	const TUINT32 uiIndexSize  = ( a_eIndexFormat == GL_UNSIGNED_INT ? 4 : 2 ) * a_uiIndexCount;
	const TUINT32 uiVertexSize = a_uiStride * a_uiVertexCount;

	void* pIndices  = DKRingAlloc( uiIndexSize, 0x10, d.uiRingIndex );
	void* pVertices = DKRingAlloc( uiVertexSize, 0x10, d.uiRingVertex );

	if ( !pIndices || !pVertices )
		return;

	TUtil::MemCopy( pIndices, a_pIndices, uiIndexSize );
	TUtil::MemCopy( pVertices, a_pVertices, uiVertexSize );
	d.uiRingIndexSize  = uiIndexSize;
	d.uiRingVertexSize = uiVertexSize;

	DrawIndexed( a_eTopology, a_uiIndexCount, DK_RING_INDEX_BUFFER, 0, a_eIndexFormat, DK_RING_VERTEX_BUFFER, a_uiStride, 0 );
}

//-----------------------------------------------------------------------------
// Viewport, scissor, clears
//-----------------------------------------------------------------------------
void TRenderGLInterface::SetViewport( TINT a_iX, TINT a_iY, TINT a_iWidth, TINT a_iHeight, TFLOAT a_fMinDepth, TFLOAT a_fMaxDepth )
{
	DKSTATE& d = *s_pDK;

	// In the scene target the rectangle is scaled to its size; m_aViewport keeps the back buffer coordinates
	const TINT iX = ScaleCoord( a_iX );
	const TINT iY = ScaleCoordY( a_iY );
	const TINT iW = TMath::Max( ScaleCoord( a_iX + a_iWidth ) - iX, 1 );
	const TINT iH = TMath::Max( ScaleCoordY( a_iY + a_iHeight ) - iY, 1 );

	if ( iW != m_aAppliedViewportSize[ 0 ] || iH != m_aAppliedViewportSize[ 1 ] || d.uiViewportConstantsSerial != d.uiSerial )
	{
		DKBindViewportConstants( iW, iH );
		m_aAppliedViewportSize[ 0 ] = iW;
		m_aAppliedViewportSize[ 1 ] = iH;
	}

	m_aViewport[ 0 ] = a_iX;
	m_aViewport[ 1 ] = a_iY;
	m_aViewport[ 2 ] = a_iWidth;
	m_aViewport[ 3 ] = a_iHeight;

	// GL's lower left origin, the device is in the same convention
	d.oViewport = { TFLOAT( iX ), TFLOAT( GetTargetHeight() - iY - iH ), TFLOAT( iW ), TFLOAT( iH ), a_fMinDepth, a_fMaxDepth };
	dkCmdBufSetViewports( d.hCmd, 0, &d.oViewport, 1 );
}

void TRenderGLInterface::SetScissorRect( TINT a_iX, TINT a_iY, TINT a_iWidth, TINT a_iHeight )
{
	DKSTATE&   d  = *s_pDK;
	const TINT iX = TMath::Max( ScaleCoord( a_iX ), 0 );
	const TINT iY = ScaleCoordY( a_iY );
	const TINT iW = TMath::Max( ScaleCoord( a_iX + a_iWidth ) - iX, 0 );
	const TINT iH = TMath::Max( ScaleCoordY( a_iY + a_iHeight ) - iY, 0 );

	d.oScissor      = { TUINT32( iX ), TUINT32( TMath::Max( GetTargetHeight() - iY - iH, 0 ) ), TUINT32( iW ), TUINT32( iH ) };
	d.bScissorDirty = TTRUE;
}

void TRenderGLInterface::ClearRegion( TINT a_iX, TINT a_iY, TINT a_iWidth, TINT a_iHeight, CLEARFLAGS a_eClearFlags, TUINT8 a_uiColorR, TUINT8 a_uiColorG, TUINT8 a_uiColorB, TFLOAT a_fZ, TUINT a_uiStencil )
{
	DKSTATE& d = *s_pDK;

	if ( !( a_eClearFlags & ( CLEARFLAGS_TARGET | CLEARFLAGS_DEPTH | CLEARFLAGS_STENCIL ) ) )
		return;

	if ( !d.bTargetBound )
		DKBindBackBuffer();

	// deko3d's clears are cut by scissor 0
	const TINT iX = TMath::Max( ScaleCoord( a_iX ), 0 );
	const TINT iY = ScaleCoordY( a_iY );
	const TINT iW = TMath::Max( ScaleCoord( a_iX + a_iWidth ) - iX, 0 );
	const TINT iH = TMath::Max( ScaleCoordY( a_iY + a_iHeight ) - iY, 0 );

	const DkScissor oRect = { TUINT32( iX ), TUINT32( TMath::Max( GetTargetHeight() - iY - iH, 0 ) ), TUINT32( iW ), TUINT32( iH ) };
	DKTRACE( " C%x(%u,%u,%u,%u #%02x%02x%02x)@%u", TUINT( a_eClearFlags ), oRect.x, oRect.y, oRect.width, oRect.height, a_uiColorR, a_uiColorG, a_uiColorB, d.oStats.uiDraws );

	// The whole scene target, colour and depth: this clear stands for the pending one, its stencil included
	if ( d.bSceneClearPending && ( a_eClearFlags & CLEARFLAGS_TARGET ) && ( a_eClearFlags & CLEARFLAGS_DEPTH ) &&
	     oRect.x == 0 && oRect.y == 0 && TINT( oRect.width ) >= d.oScene.iWidth && TINT( oRect.height ) >= d.oScene.iHeight )
	{
		d.bSceneClearPending = TFALSE;
		if ( !( a_eClearFlags & CLEARFLAGS_STENCIL ) )
		{
			a_eClearFlags = CLEARFLAGS( a_eClearFlags | CLEARFLAGS_STENCIL );
			a_uiStencil   = 0;
		}
	}

	DKFlushPending();
	dkCmdBufSetScissors( d.hCmd, 0, &oRect, 1 );
	d.bScissorDirty = TTRUE;

	if ( a_eClearFlags & CLEARFLAGS_TARGET )
		dkCmdBufClearColorFloat( d.hCmd, 0, DkColorMask_RGBA, a_uiColorR * ( 1.0f / 255.0f ), a_uiColorG * ( 1.0f / 255.0f ), a_uiColorB * ( 1.0f / 255.0f ), 1.0f );

	if ( a_eClearFlags & ( CLEARFLAGS_DEPTH | CLEARFLAGS_STENCIL ) )
	{
		TMath::Clip( a_fZ, 0.0f, 1.0f );
		dkCmdBufClearDepthStencil( d.hCmd, ( a_eClearFlags & CLEARFLAGS_DEPTH ) != 0, a_fZ, ( a_eClearFlags & CLEARFLAGS_STENCIL ) ? 0xFF : 0, TUINT8( a_uiStencil ) );
	}
}

//-----------------------------------------------------------------------------
// The scene target: resolution scale and MSAA
//-----------------------------------------------------------------------------
void TRenderGLInterface::DestroySceneTarget()
{
	DKDestroyTarget( s_pDK->oScene );
	DKDestroyTarget( s_pDK->oResolve );
	m_iSceneTargetWidth = m_iSceneTargetHeight = m_iSceneTargetSamples = 0;
}

void TRenderGLInterface::BeginSceneTarget()
{
	if ( m_bSceneTargetActive || ( m_iSceneScaleNum == m_iSceneScaleDen && m_iSceneSamples == 0 ) )
		return;

	DKSTATE&   d       = *s_pDK;
	const TINT iWidth  = TMath::Max( TINT( m_uiBackBufferWidth ) * m_iSceneScaleNum / m_iSceneScaleDen, 1 );
	const TINT iHeight = TMath::Max( TINT( m_uiBackBufferHeight ) * m_iSceneScaleNum / m_iSceneScaleDen, 1 );

	if ( d.oScene.iWidth != iWidth || d.oScene.iHeight != iHeight || d.oScene.iSamples != m_iSceneSamples )
	{
		DestroySceneTarget();

		const TBOOL bScaled = iWidth != TINT( m_uiBackBufferWidth ) || iHeight != TINT( m_uiBackBufferHeight );
		TBOOL       bOk     = DKCreateTarget( d.oScene, iWidth, iHeight, m_iSceneSamples, TTRUE );

		// MSAA at a lower resolution is resolved first, then scaled; at full size it's resolved into the back buffer
		if ( bOk && m_iSceneSamples > 1 && bScaled )
			bOk = DKCreateTarget( d.oResolve, iWidth, iHeight, 0, TFALSE );

		if ( !bOk )
		{
			TERROR( "Scene target %dx%d (%d samples) could not be made, drawing to the back buffer\n", iWidth, iHeight, m_iSceneSamples );
			DestroySceneTarget();
			m_iSceneScaleNum = m_iSceneScaleDen = 1;
			m_iSceneSamples  = 0;
			return;
		}

		m_iSceneTargetWidth   = iWidth;
		m_iSceneTargetHeight  = iHeight;
		m_iSceneTargetSamples = m_iSceneSamples;
		Switch_LogDiagnostic( "graphics", "deko3d scene target %dx%d, %d samples\n", iWidth, iHeight, m_iSceneSamples );
	}

	DKBindTarget( &d.oScene.oColour, &d.oScene.oDepth, d.oScene.iSamples );
	m_bSceneTargetActive = TTRUE;

	// BeginScene starts the back buffer the same way (deferred: see DKFlushSceneClear)
	d.bSceneClearPending = TTRUE;
	if ( !d.oOptions.bDeferSceneClear )
		DKFlushSceneClear();
	InvalidateStateCache();
	SetViewport( m_aViewport[ 0 ], m_aViewport[ 1 ], m_aViewport[ 2 ], m_aViewport[ 3 ] );
}

// The resolve program's shader blob, or -1 (not in dk_shaders.inc)
static TINT DKResolveBlob()
{
	static TINT s_iBlob = -2;

	if ( s_iBlob == -2 )
	{
		s_iBlob = -1;
		for ( TUINT32 i = 0; i < DK_NUM_SHADER_BLOBS; i++ )
			if ( !strcmp( s_aDkShaders[ i ].szProgram, "resolve" ) ) { s_iBlob = TINT( i ); break; }
	}

	return s_iBlob;
}

// Averages the samples of the multisampled texture a_uiTexture into the bound target of the same size: one fullscreen
// triangle, no blending, no depth, outside of the state cache
static void DKDrawResolve( TUINT32 a_uiTexture, TINT a_iWidth, TINT a_iHeight )
{
	DKSTATE& d    = *s_pDK;
	DkCmdBuf hCmd = d.hCmd;
	const TINT iBlob = DKResolveBlob();

	const DkShader* apShaders[] = { &d.aShaders[ iBlob ][ 0 ], &d.aShaders[ iBlob ][ 1 ] };
	dkCmdBufBindShaders( hCmd, DkStageFlag_GraphicsMask, apShaders, 2 );
	dkCmdBufBindVtxAttribState( hCmd, TNULL, 0 );
	dkCmdBufBindVtxBufferState( hCmd, TNULL, 0 );
	dkCmdBufBindTexture( hCmd, DkStage_Fragment, 0, dkMakeTextureHandle( a_uiTexture, DKSamplerIndex( TRenderGLInterface::TEXTUREFILTER_POINT, TRenderGLInterface::TEXTUREFILTER_POINT, TRenderGLInterface::TEXTUREFILTER_NONE, ADDRESSINGMODE_CLAMP, ADDRESSINGMODE_CLAMP ) ) );

	DkColorState oColour;
	dkColorStateDefaults( &oColour );
	oColour.blendEnableMask = 0;
	dkCmdBufBindColorState( hCmd, &oColour );
	DkColorWriteState oWrite;
	dkColorWriteStateDefaults( &oWrite );
	dkCmdBufBindColorWriteState( hCmd, &oWrite );
	DkDepthStencilState oDepth;
	dkDepthStencilStateDefaults( &oDepth );
	oDepth.depthTestEnable  = 0;
	oDepth.depthWriteEnable = 0;
	dkCmdBufBindDepthStencilState( hCmd, &oDepth );
	DkRasterizerState oRasterizer;
	dkRasterizerStateDefaults( &oRasterizer );
	oRasterizer.cullMode = DkFace_None;
	dkCmdBufBindRasterizerState( hCmd, &oRasterizer );

	const DkViewport oViewport = { 0.0f, 0.0f, TFLOAT( a_iWidth ), TFLOAT( a_iHeight ), 0.0f, 1.0f };
	const DkScissor  oScissor  = { 0, 0, 16384, 16384 };
	dkCmdBufSetViewports( hCmd, 0, &oViewport, 1 );
	dkCmdBufSetScissors( hCmd, 0, &oScissor, 1 );
	dkCmdBufDraw( hCmd, DkPrimitive_Triangles, 3, 1, 0, 0 );
	d.oStats.uiDraws++;
}

// Draws a_uiTexture over the whole bound target with the fixed function program, outside of the state cache
void TRenderGLInterface::DKDrawFullscreen( TUINT32 a_uiTexture, TINT a_iTargetWidth, TINT a_iTargetHeight, TFLOAT a_fU0, TFLOAT a_fV0, TFLOAT a_fU1, TFLOAT a_fV1, TINT a_iX, TINT a_iY, TINT a_iW, TINT a_iH )
{
	DKSTATE& d    = *s_pDK;
	DkCmdBuf hCmd = d.hCmd;
	DKTRACE( " F(%d,%d,%d,%d)@%u", a_iX, a_iY, a_iW, a_iH, d.oStats.uiDraws );
	DKFlushPending();

	if ( d.uiPendingInvalidate )
	{
		// New descriptors only need the caches dropped; uploads also wait for the copy engine
		DKBarrier( d.bPendingWait ? DkBarrier_Full : DkBarrier_None, d.uiPendingInvalidate );
		d.uiPendingInvalidate = 0;
		d.bPendingWait        = TFALSE;
	}

	const GLuint     uiProgram   = d.aPrograms[ m_uiFixedFunctionProgram ].uiNoAlphaTest ? d.aPrograms[ m_uiFixedFunctionProgram ].uiNoAlphaTest : m_uiFixedFunctionProgram;
	const DKPROGRAM& rProgram    = d.aPrograms[ uiProgram ];
	const DkShader*  apShaders[] = { &d.aShaders[ rProgram.uiBlob ][ 0 ], &d.aShaders[ rProgram.uiBlob ][ 1 ] };
	dkCmdBufBindShaders( hCmd, DkStageFlag_GraphicsMask, apShaders, 2 );

	const DKLAYOUT& rLayout = DKGetLayout( &ms_oFixedFunctionLayout );
	dkCmdBufBindVtxAttribState( hCmd, rLayout.aAttributes, rLayout.uiNumAttributes );
	const DkVtxBufferState oStride = { sizeof( FixedFunctionVertex ), 0 };
	dkCmdBufBindVtxBufferState( hCmd, &oStride, 1 );

	DkGpuAddr            uiVertices;
	FixedFunctionVertex* pVertices = TSTATICCAST( FixedFunctionVertex, DKRingAlloc( sizeof( FixedFunctionVertex ) * 4, 0x10, uiVertices ) );
	const TFLOAT         aX[ 4 ]   = { -1.0f, 1.0f, -1.0f, 1.0f };
	const TFLOAT         aY[ 4 ]   = { -1.0f, -1.0f, 1.0f, 1.0f };
	const TFLOAT         aU[ 4 ]   = { a_fU0, a_fU1, a_fU0, a_fU1 };
	const TFLOAT         aV[ 4 ]   = { a_fV0, a_fV0, a_fV1, a_fV1 };

	for ( TINT i = 0; i < 4; i++ )
		pVertices[ i ] = { { aX[ i ], aY[ i ], 0.5f }, 0xFFFFFFFF, { aU[ i ], aV[ i ] } };

	dkCmdBufBindVtxBuffer( hCmd, 0, uiVertices, sizeof( FixedFunctionVertex ) * 4 );

	// Identity transform, no alpha test, modulated by the texture; no half pixel offset
	DkGpuAddr uiConstants;
	TFLOAT*   pConstants = TSTATICCAST( TFLOAT, DKRingAlloc( 0x200, DK_UNIFORM_BUF_ALIGNMENT, uiConstants ) );
	TUtil::MemClear( pConstants, 0x200 );
	pConstants[ 0 ] = pConstants[ 5 ] = pConstants[ 10 ] = pConstants[ 15 ] = 1.0f;
	pConstants[ 19 ]                                                       = 1.0f;
	dkCmdBufBindUniformBuffer( hCmd, DkStage_Vertex, 0, uiConstants, 0x100 );
	dkCmdBufBindUniformBuffer( hCmd, DkStage_Fragment, 0, uiConstants, 0x100 );
	dkCmdBufBindUniformBuffer( hCmd, DkStage_Vertex, 1, uiConstants + 0x100, 0x100 ); // zeros: no half pixel offset

	dkCmdBufBindTexture( hCmd, DkStage_Fragment, 0, dkMakeTextureHandle( a_uiTexture, DKSamplerIndex( TEXTUREFILTER_LINEAR, TEXTUREFILTER_LINEAR, TEXTUREFILTER_NONE, ADDRESSINGMODE_CLAMP, ADDRESSINGMODE_CLAMP ) ) );

	DkColorState oColour;
	dkColorStateDefaults( &oColour );
	oColour.blendEnableMask = 0;
	dkCmdBufBindColorState( hCmd, &oColour );
	DkColorWriteState oWrite;
	dkColorWriteStateDefaults( &oWrite );
	dkCmdBufBindColorWriteState( hCmd, &oWrite );
	DkDepthStencilState oDepth;
	dkDepthStencilStateDefaults( &oDepth );
	oDepth.depthTestEnable  = 0;
	oDepth.depthWriteEnable = 0;
	dkCmdBufBindDepthStencilState( hCmd, &oDepth );
	DkRasterizerState oRasterizer;
	dkRasterizerStateDefaults( &oRasterizer );
	oRasterizer.cullMode = DkFace_None;
	dkCmdBufBindRasterizerState( hCmd, &oRasterizer );

	const DkViewport oViewport = { TFLOAT( a_iX ), TFLOAT( a_iY ), TFLOAT( a_iW ), TFLOAT( a_iH ), 0.0f, 1.0f };
	const DkScissor  oScissor  = { 0, 0, 16384, 16384 };
	dkCmdBufSetViewports( hCmd, 0, &oViewport, 1 );
	dkCmdBufSetScissors( hCmd, 0, &oScissor, 1 );

	dkCmdBufDraw( hCmd, DkPrimitive_TriangleStrip, 4, 1, 0, 0 );

	// Everything above was outside of the state cache
	InvalidateStateCache();
	m_bConstantBufferChanged = TTRUE;
	m_aAppliedViewportSize[ 0 ] = m_aAppliedViewportSize[ 1 ] = 0;
}

void TRenderGLInterface::EndSceneTarget()
{
	if ( !m_bSceneTargetActive )
		return;

	DKSTATE&    d       = *s_pDK;
	const TBOOL bScaled = d.oScene.iWidth != TINT( m_uiBackBufferWidth ) || d.oScene.iHeight != TINT( m_uiBackBufferHeight );

	m_bSceneTargetActive = TFALSE;

	DKFlushPending();
	DKAcquireBackBuffer();
	DkImageView oBackBuffer;
	dkImageViewDefaults( &oBackBuffer, &d.aSwapImages[ d.iSwapSlot ] );

	dkCmdBufReportCounter( d.hCmd, DkCounter_Timestamp, d.uiTimestamps + d.uiFrame * DK_TIMESTAMP_STRIDE + 16 );
	d.bSceneStamped = TTRUE;

	// At full size the resolve can be a draw into the back buffer: no 2D engine, and no Full barrier after it
	const TBOOL bDrawResolve = d.oScene.iSamples > 1 && !bScaled && d.oOptions.bShaderResolve && d.oScene.uiTexture && DKResolveBlob() >= 0;

	if ( bDrawResolve )
	{
		// The draw samples what the scene's draws wrote: they finish, and the texture cache drops what it held
		DKBarrier( DkBarrier_Fragments, DkInvalidateFlags_Image );
		DKBindTarget( &d.aSwapImages[ d.iSwapSlot ], &d.oBackDepth, 0 );
		DKDrawResolve( d.oScene.uiTexture, d.oScene.iWidth, d.oScene.iHeight );
	}
	else if ( d.oScene.iSamples > 1 )
	{
		// The 2D engine reads what the scene's draws wrote
		DKBarrier( DkBarrier_Fragments, 0 );

		DkImageView oScene;
		dkImageViewDefaults( &oScene, &d.oScene.oColour );

		if ( bScaled )
		{
			DkImageView oResolve;
			dkImageViewDefaults( &oResolve, &d.oResolve.oColour );
			dkCmdBufResolveImage( d.hCmd, &oScene, &oResolve );
		}
		else
		{
			// Straight into the back buffer
			dkCmdBufResolveImage( d.hCmd, &oScene, &oBackBuffer );
		}

		// The GUI's draws (or the scaled copy) come after the 2D engine's writes
		DKBarrier( DkBarrier_Full, bScaled ? DkInvalidateFlags_Image : 0 );
	}

	if ( !bDrawResolve )
		DKBindTarget( &d.aSwapImages[ d.iSwapSlot ], &d.oBackDepth, 0 );

	if ( bScaled )
	{
		// Bilinear, like the GL renderer's linear blit. Without MSAA the scene's colour is read by the next draw
		if ( d.oScene.iSamples <= 1 )
			DKBarrier( DkBarrier_Fragments, DkInvalidateFlags_Image );
		DKDrawFullscreen( d.oScene.iSamples > 1 ? d.oResolve.uiTexture : d.oScene.uiTexture, m_uiBackBufferWidth, m_uiBackBufferHeight, 0.0f, 0.0f, 1.0f, 1.0f, 0, 0, m_uiBackBufferWidth, m_uiBackBufferHeight );
	}

	// The GUI is drawn over it; the back buffer's depth wasn't used this frame
	const DkScissor oAll = { 0, 0, 16384, 16384 };
	dkCmdBufSetScissors( d.hCmd, 0, &oAll, 1 );
	dkCmdBufClearDepthStencil( d.hCmd, true, 1.0f, 0, 0 );

	InvalidateStateCache();
	SetViewport( m_aViewport[ 0 ], m_aViewport[ 1 ], m_aViewport[ 2 ], m_aViewport[ 3 ] );
}

//-----------------------------------------------------------------------------
// Legal notice splash, before the original intros (see TLegalNotice_DK.cpp)
//-----------------------------------------------------------------------------
TBOOL TRenderGLInterface::DKShowImage( TUINT32 a_uiTexture, TINT a_iImageWidth, TINT a_iImageHeight )
{
	DKSTATE& d = *s_pDK;

	DKBindBackBuffer();

	const DkScissor oAll = { 0, 0, 16384, 16384 };
	dkCmdBufSetScissors( d.hCmd, 0, &oAll, 1 );
	dkCmdBufClearColorFloat( d.hCmd, 0, DkColorMask_RGBA, 0.0f, 0.0f, 0.0f, 1.0f );

	// Fit the image into the screen, keeping its aspect ratio; its rows are stored top first
	const TINT iScreenW = m_uiBackBufferWidth, iScreenH = m_uiBackBufferHeight;
	TINT       iDstW = iScreenW, iDstH = TINT( TINT64( iScreenW ) * a_iImageHeight / a_iImageWidth );
	if ( iDstH > iScreenH ) { iDstH = iScreenH; iDstW = TINT( TINT64( iScreenH ) * a_iImageWidth / a_iImageHeight ); }

	DKDrawFullscreen( a_uiTexture, iScreenW, iScreenH, 0.0f, 1.0f, 1.0f, 0.0f, ( iScreenW - iDstW ) / 2, ( iScreenH - iDstH ) / 2, iDstW, iDstH );
	DKPresent();
	return TTRUE;
}

TOSHI_NAMESPACE_END

void Switch_GpuMark( const char* a_szName )
{
	Toshi::DKGpuMark( a_szName );
}
