// sm1_glsl.h - Direct3D shader model 1 bytecode (vs_1_x, ps_1_1 - ps_1_3) to GLSL.
//
// Part of the OpenGL device under the port's Direct3D 9 interface (port/gl/d3d9_gl.cpp). The output
// is GLSL that compiles as desktop GLSL 1.20 and as GLSL ES 1.00 once the device prepends its
// prelude (#version and precision lines), so the same code serves Linux, the PS5 (OSMesa) and the Vita.
//
// Interface between the stages and the device:
//   vertex inputs   attribute vec4 d3d_in0..15 (D3D input register vN; port/compat maps declaration
//                                               semantics to registers, d3d9_gl.cpp binds attribute N to
//                                               the element whose semantic maps to N); uniform vec4
//                                               u_bgra[4] component N = 1 swizzles a D3DCOLOR input;
//                                               u_incount[4] component N = the components input N
//                                               really has (the rest become 0, 0, 1 in the shader)
//   vertex consts   uniform vec4 vc[96]
//   varyings        vec4 vd0, vd1 (oD0, oD1), vt0..vt3 (oT0..oT3: ps_1_x reads at most four;
//                   oT4..oT7 and oFog are written to locals, keeping within the Vita's varyings)
//   vertex output   d3d_pos (vec4, D3D clip space): the device's epilogue converts it to gl_Position
//                   (y flip, depth range, half-pixel offset) and sets gl_PointSize from d3d_psize
//                   when the shader writes oPts (Sm1Info::bWritesPointSize), else from the device's
//                   point size state
//   pixel consts    uniform vec4 pc[8]
//   pixel samplers  uniform sampler2D / samplerCube s0..s3 (per-stage kind from nCubeMask)
//   bump matrices   uniform vec4 u_bumpmat[4] (stage N: m00, m01, m10, m11 from D3DTSS_BUMPENVMAT*)
//   pixel output    d3d_color (vec4, r0 at the end); the device's epilogue does alpha test and
//                   writes gl_FragColor
#pragma once
#include <stdint.h>
#include <string>

struct Sm1Info
{
	bool bPixel = false;
	int nMajor = 0, nMinor = 0;
	uint32_t nInputMask = 0;		// vertex: v registers read
	uint32_t nTexStageMask = 0;		// pixel: stages sampled
	uint32_t nBumpStageMask = 0;	// pixel: stages whose bump matrix is used
	bool bWritesPointSize = false;	// vertex: oPts written
	bool bWritesFog = false;
	int nMaxConst = -1;				// highest constant register read (relative addressing: 95)
	uint32_t nTexQMask = 0;			// vertex: oTn whose w is written on its own (a projective coordinate)
};

// Translates a shader's token stream (version token first, D3DSIO_END last). Returns false and
// fills *pError for anything outside shader model 1. For pixel shaders, bit N of nCubeMask makes
// sampler N a samplerCube and bit N of nSignedMask decodes stage N's texels as signed (bump maps
// uploaded with a +128 bias in their first two channels). Bits 8+N / 12+N / 16+N of nSignedMask: stage N
// has D3DTTFF_PROJECTED with 4 / 3 / 2 coordinates (its tex sample divides by w / z / y).
bool sm1_Translate( const uint32_t *pTokens, uint32_t nCubeMask, uint32_t nSignedMask,
					std::string *pGlsl, Sm1Info *pInfo, std::string *pError );

// Number of DWORDs in the token stream, END token included (0 if malformed).
size_t sm1_TokenCount( const uint32_t *pTokens );
