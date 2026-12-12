#pragma once

#if defined( TOSHI_SKU_WASM )
#  include <GLES3/gl3.h>
#  include <GLES2/gl2ext.h>
#elif defined( TOSHI_SKU_SWITCH )
// Mesa (nouveau) desktop GL 3.3 core through glad, same shaders as the PC GL renderer
#  include <glad/glad.h>
#else
#  define GLEW_STATIC
#  include <GL/glew.h>
#endif

#ifndef GL_COMPRESSED_RGBA_S3TC_DXT1_EXT
#  define GL_COMPRESSED_RGBA_S3TC_DXT1_EXT 0x83F1
#  define GL_COMPRESSED_RGBA_S3TC_DXT3_EXT 0x83F2
#  define GL_COMPRESSED_RGBA_S3TC_DXT5_EXT 0x83F3
#endif
