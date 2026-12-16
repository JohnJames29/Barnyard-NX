// Barnyard-NX: legal notice splash, shown once at startup before the original game intros.
// The image (nx/legal-notice.jpg, Barnyard-NX's own artwork) is embedded in the executable and drawn with a
// framebuffer blit, so no shaders or game resources are needed. It stays up for a few seconds; A or Plus skips it
// after the first second.
#include "ToshiPCH.h"

#include <switch.h>
#include <SDL2/SDL.h>
#ifdef BNX_DEKO3D
#  include "Platform/GL/TRenderInterface_GL.h"
#else
#  include <glad/glad.h>
#endif

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#include <stb_image.h>

__asm__( ".section .rodata\n"
         ".balign 16\n"
         ".global g_aBnxLegalNotice\n"
         "g_aBnxLegalNotice:\n"
         ".incbin \"" BNX_LEGAL_NOTICE_JPG "\"\n"
         ".global g_aBnxLegalNoticeEnd\n"
         "g_aBnxLegalNoticeEnd:\n"
         ".previous\n" );

extern "C" const unsigned char g_aBnxLegalNotice[];
extern "C" const unsigned char g_aBnxLegalNoticeEnd[];

#ifdef BNX_DEKO3D

// deko3d: the image is a texture of the renderer, drawn fitted to the screen each frame
void Switch_ShowLegalNotice( Toshi::TRenderGLInterface* a_pRenderer )
{
	int            iW = 0, iH = 0, iComp = 0;
	unsigned char* pPixels = stbi_load_from_memory( g_aBnxLegalNotice, int( g_aBnxLegalNoticeEnd - g_aBnxLegalNotice ), &iW, &iH, &iComp, 4 );

	if ( !pPixels )
		return;

	const GLuint uiTexture = a_pRenderer->CreateTexture( iW, iH, pPixels, Toshi::TRenderGLInterface::TEXTUREFLAGS_NONE );
	stbi_image_free( pPixels );

	if ( !uiTexture )
		return;

	PadState oPad;
	padInitializeDefault( &oPad );

	const u64 uiStart = armGetSystemTick();

	while ( appletMainLoop() )
	{
		const u64 uiNs = armTicksToNs( armGetSystemTick() - uiStart );
		if ( uiNs >= 5000000000ULL ) break;

		padUpdate( &oPad );
		if ( uiNs >= 1000000000ULL && ( padGetButtonsDown( &oPad ) & ( HidNpadButton_A | HidNpadButton_Plus ) ) ) break;

		a_pRenderer->DKShowImage( uiTexture, iW, iH );
	}

	a_pRenderer->DestroyTexture( uiTexture );
}

#else

void Switch_ShowLegalNotice( SDL_Window* a_pWindow, int a_iWidth, int a_iHeight )
{
	int            iW = 0, iH = 0, iComp = 0;
	unsigned char* pPixels = stbi_load_from_memory( g_aBnxLegalNotice, int( g_aBnxLegalNoticeEnd - g_aBnxLegalNotice ), &iW, &iH, &iComp, 4 );

	if ( !pPixels )
		return;

	GLuint uiTex = 0, uiFbo = 0;
	glGenTextures( 1, &uiTex );
	glBindTexture( GL_TEXTURE_2D, uiTex );
	glPixelStorei( GL_UNPACK_ALIGNMENT, 4 );
	glTexImage2D( GL_TEXTURE_2D, 0, GL_RGBA8, iW, iH, 0, GL_RGBA, GL_UNSIGNED_BYTE, pPixels );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR );
	stbi_image_free( pPixels );

	glGenFramebuffers( 1, &uiFbo );
	glBindFramebuffer( GL_READ_FRAMEBUFFER, uiFbo );
	glFramebufferTexture2D( GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, uiTex, 0 );
	glBindFramebuffer( GL_DRAW_FRAMEBUFFER, 0 );

	// Fit the image into the screen, keeping its aspect ratio
	int iDstW = a_iWidth, iDstH = int( TINT64( a_iWidth ) * iH / iW );
	if ( iDstH > a_iHeight ) { iDstH = a_iHeight; iDstW = int( TINT64( a_iHeight ) * iW / iH ); }
	const int iX = ( a_iWidth - iDstW ) / 2, iY = ( a_iHeight - iDstH ) / 2;

	PadState oPad;
	padInitializeDefault( &oPad );

	const u64 uiStart = armGetSystemTick();

	while ( appletMainLoop() )
	{
		const u64 uiNs = armTicksToNs( armGetSystemTick() - uiStart );
		if ( uiNs >= 5000000000ULL ) break;

		padUpdate( &oPad );
		if ( uiNs >= 1000000000ULL && ( padGetButtonsDown( &oPad ) & ( HidNpadButton_A | HidNpadButton_Plus ) ) ) break;

		glClearColor( 0.0f, 0.0f, 0.0f, 1.0f );
		glClear( GL_COLOR_BUFFER_BIT );
		// The image rows are stored top first: flip vertically while blitting
		glBlitFramebuffer( 0, 0, iW, iH, iX, iY + iDstH, iX + iDstW, iY, GL_COLOR_BUFFER_BIT, GL_LINEAR );
		SDL_GL_SwapWindow( a_pWindow );
	}

	glBindFramebuffer( GL_FRAMEBUFFER, 0 );
	glDeleteFramebuffers( 1, &uiFbo );
	glDeleteTextures( 1, &uiTex );
}

#endif
