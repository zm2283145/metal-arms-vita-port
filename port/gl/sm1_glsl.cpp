// sm1_glsl.cpp - Direct3D shader model 1 bytecode to GLSL (see sm1_glsl.h).
//
// Token format (D3D8/D3D9 SM1): an instruction token holds the opcode in bits 0-15 (bit 30 marks a
// pixel shader co-issued "+" instruction); SM1 instruction tokens carry no length, so the operand
// count comes from the opcode table below. Parameter tokens: register number bits 0-10, register
// type bits 28-30 (+ bits 11-12 << 3), bit 13 relative addressing (vs: c[a0.x + n]); destinations
// have the write mask in bits 16-19, result modifiers (saturate) in bits 20-23 and the shift scale in
// bits 24-27; sources have the swizzle in bits 16-23 and the source modifier in bits 24-27.
#include "sm1_glsl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>
#include <algorithm>

namespace {

enum
{
	OP_NOP = 0, OP_MOV, OP_ADD, OP_SUB, OP_MAD, OP_MUL, OP_RCP, OP_RSQ, OP_DP3, OP_DP4, OP_MIN, OP_MAX,
	OP_SLT, OP_SGE, OP_EXP, OP_LOG, OP_LIT, OP_DST, OP_LRP, OP_FRC, OP_M4x4, OP_M4x3, OP_M3x4, OP_M3x3,
	OP_M3x2,
	OP_DCL = 31,
	OP_TEXCOORD = 64, OP_TEXKILL, OP_TEX, OP_TEXBEM, OP_TEXBEML, OP_TEXREG2AR, OP_TEXREG2GB,
	OP_TEXM3x2PAD, OP_TEXM3x2TEX, OP_TEXM3x3PAD, OP_TEXM3x3TEX, OP_TEXM3x3DIFF, OP_TEXM3x3SPEC,
	OP_TEXM3x3VSPEC, OP_EXPP, OP_LOGP, OP_CND, OP_DEF, OP_TEXREG2RGB, OP_TEXDP3TEX, OP_TEXM3x2DEPTH,
	OP_TEXDP3, OP_TEXM3x3, OP_TEXDEPTH, OP_CMP, OP_BEM,
	OP_PHASE = 0xFFFD, OP_COMMENT = 0xFFFE, OP_END = 0xFFFF,
};

enum
{
	REG_TEMP = 0, REG_INPUT = 1, REG_CONST = 2, REG_ADDR_TEX = 3, REG_RASTOUT = 4, REG_ATTROUT = 5,
	REG_TEXCRDOUT = 6,
};

struct Param
{
	uint32_t tok;
	int Type() const { return (int)( ( ( tok >> 28 ) & 7 ) | ( ( tok >> 8 ) & 0x18 ) ); }
	int Num() const { return (int)( tok & 0x7FF ); }
	bool Relative() const { return ( tok & ( 1u << 13 ) ) != 0; }
	uint32_t Mask() const { return ( tok >> 16 ) & 0xF; }
	bool Sat() const { return ( tok & ( 1u << 20 ) ) != 0; }
	int Shift() const { int n = (int)( ( tok >> 24 ) & 0xF ); return n >= 8 ? n - 16 : n; }
	uint32_t Swizzle() const { return ( tok >> 16 ) & 0xFF; }
	int SrcMod() const { return (int)( ( tok >> 24 ) & 0xF ); }
};

struct Translator
{
	const uint32_t *p = nullptr;
	bool bPixel = false;
	int nMajor = 0, nMinor = 0;
	uint32_t nCube = 0, nSigned = 0;
	Sm1Info info;
	std::string body, decls, err;
	bool abDef[96] = {};
	bool abTexWritten[8] = {};
	bool bUsesA0 = false;
	int nTemp = 0;		// co-issue staging temporaries

	bool Fail( const char *fmt, int n )
	{
		char sz[160];
		snprintf( sz, sizeof(sz), fmt, n );
		err = sz;
		return false;
	}

	static const char *Comp( int i ) { static const char *a[] = { "x", "y", "z", "w" }; return a[i & 3]; }

	std::string RegName( const Param &r, bool bDest )
	{
		char sz[64];
		const int n = r.Num();
		switch( r.Type() )
		{
		case REG_TEMP: snprintf( sz, sizeof(sz), "r%d", n ); break;
		case REG_INPUT:
			if( bPixel ) snprintf( sz, sizeof(sz), "vcol%d", n );
			else { snprintf( sz, sizeof(sz), "v%d", n ); info.nInputMask |= 1u << ( n & 31 ); }
			break;
		case REG_CONST:
			if( r.Relative() && !bPixel )
			{
				bUsesA0 = true;
				info.nMaxConst = 95;
				snprintf( sz, sizeof(sz), "vc[clamp(a0 + %d, 0, 95)]", n );
			}
			else
			{
				if( !bPixel && n < 96 && abDef[n] ) snprintf( sz, sizeof(sz), "k%d", n );
				else if( bPixel && n < 8 && abDef[n] ) snprintf( sz, sizeof(sz), "k%d", n );
				else snprintf( sz, sizeof(sz), bPixel ? "pc[%d]" : "vc[%d]", n );
				if( n > info.nMaxConst ) info.nMaxConst = n;
			}
			break;
		case REG_ADDR_TEX:
			if( bPixel ) snprintf( sz, sizeof(sz), "t%d", n );
			else { bUsesA0 = true; snprintf( sz, sizeof(sz), bDest ? "a0f" : "vec4(float(a0))" ); }
			break;
		case REG_RASTOUT:
			if( n == 0 ) snprintf( sz, sizeof(sz), "d3d_pos" );
			else if( n == 1 ) { info.bWritesFog = true; snprintf( sz, sizeof(sz), "ofog" ); }
			else { info.bWritesPointSize = true; snprintf( sz, sizeof(sz), "opts" ); }
			break;
		case REG_ATTROUT: snprintf( sz, sizeof(sz), "vd%d", n & 1 ); break;
		case REG_TEXCRDOUT: snprintf( sz, sizeof(sz), "vt%d", n & 7 ); break;
		default: snprintf( sz, sizeof(sz), "unknown%d_%d", r.Type(), n ); break;
		}
		return sz;
	}

	// A source operand as a vec4 expression (swizzle and modifier applied).
	std::string Src( const Param &r )
	{
		std::string s = RegName( r, false );
		const uint32_t sw = r.Swizzle();
		if( sw != 0xE4 )
		{
			s = "(" + s + ")." ;
			for( int i = 0; i < 4; i++ ) s += Comp( ( sw >> ( i * 2 ) ) & 3 );
		}
		switch( r.SrcMod() )
		{
		case 0: break;
		case 1: s = "(-" + s + ")"; break;								// neg
		case 2: s = "(" + s + " - 0.5)"; break;							// _bias
		case 3: s = "(0.5 - " + s + ")"; break;							// -_bias
		case 4: s = "(" + s + " * 2.0 - 1.0)"; break;					// _bx2
		case 5: s = "(1.0 - " + s + " * 2.0)"; break;					// -_bx2
		case 6: s = "(1.0 - " + s + ")"; break;							// 1 - x
		case 7: s = "(" + s + " * 2.0)"; break;							// _x2
		case 8: s = "(" + s + " * -2.0)"; break;						// -_x2
		case 9: s = "(" + s + " / vec4(" + s + ".z))"; break;			// _dz
		case 10: s = "(" + s + " / vec4(" + s + ".w))"; break;			// _dw
		case 11: s = "abs(" + s + ")"; break;
		case 12: s = "(-abs(" + s + "))"; break;
		default: break;
		}
		return s;
	}

	// The scalar a scalar instruction reads: the swizzled source's last component (D3D uses .w when
	// no replicate swizzle is given).
	std::string Scalar( const Param &r ) { return "(" + Src( r ) + ").w"; }

	static std::string MaskSuffix( uint32_t m )
	{
		if( m == 0xF || m == 0 ) return "";
		std::string s = ".";
		for( int i = 0; i < 4; i++ ) if( m & ( 1u << i ) ) s += Comp( i );
		return s;
	}

	// dst = expr (a vec4 expression), with shift, saturate and write mask.
	std::string Assign( const Param &d, const std::string &expr )
	{
		std::string e = expr;
		const int nShift = d.Shift();
		if( nShift > 0 ) { char sz[16]; snprintf( sz, sizeof(sz), " * %.1f", (float)( 1 << nShift ) ); e = "(" + e + sz + ")"; }
		else if( nShift < 0 ) { char sz[16]; snprintf( sz, sizeof(sz), " * %.4f", 1.0f / (float)( 1 << -nShift ) ); e = "(" + e + sz + ")"; }
		if( d.Sat() ) e = "clamp(" + e + ", 0.0, 1.0)";
		const std::string dn = RegName( d, true );
		if( d.Type() == REG_RASTOUT && d.Num() != 0 )		// oFog / oPts are scalars
			return "\t" + dn + " = (" + e + ").x;\n";
		if( !bPixel && d.Type() == REG_ADDR_TEX )			// mov a0.x: round to nearest
			return "\ta0 = int(floor((" + e + ").x + 0.5));\n";
		const std::string m = MaskSuffix( d.Mask() );
		// The shadow and flashlight vertex shaders compute oTn.w alone (dp4 oTn.w): a projective
		// coordinate, divided on the original hardware; the pixel stage divides it here.
		if( !bPixel && d.Type() == REG_TEXCRDOUT && d.Mask() == 0x8 ) info.nTexQMask |= 1u << ( d.Num() & 7 );
		return "\t" + dn + m + " = (" + e + ")" + m + ";\n";
	}

	static int SrcCount( int op, bool bPixel, int nMinor )
	{
		switch( op )
		{
		case OP_NOP: case OP_PHASE: return -1;		// no destination
		case OP_MOV: case OP_RCP: case OP_RSQ: case OP_EXP: case OP_LOG: case OP_LIT: case OP_FRC:
		case OP_EXPP: case OP_LOGP: return 1;
		case OP_ADD: case OP_SUB: case OP_MUL: case OP_DP3: case OP_DP4: case OP_MIN: case OP_MAX:
		case OP_SLT: case OP_SGE: case OP_DST: case OP_M4x4: case OP_M4x3: case OP_M3x4: case OP_M3x3:
		case OP_M3x2: case OP_BEM: return 2;
		case OP_MAD: case OP_LRP: case OP_CND: case OP_CMP: return 3;
		case OP_TEXCOORD: case OP_TEX: return ( bPixel && nMinor >= 4 ) ? 1 : 0;
		case OP_TEXKILL: case OP_TEXDEPTH: return 0;
		case OP_TEXBEM: case OP_TEXBEML: case OP_TEXREG2AR: case OP_TEXREG2GB: case OP_TEXM3x2PAD:
		case OP_TEXM3x2TEX: case OP_TEXM3x3PAD: case OP_TEXM3x3TEX: case OP_TEXM3x3DIFF:
		case OP_TEXM3x3VSPEC: case OP_TEXREG2RGB: case OP_TEXDP3TEX: case OP_TEXM3x2DEPTH: case OP_TEXDP3:
		case OP_TEXM3x3: return 1;
		case OP_TEXM3x3SPEC: return 2;
		default: return -2;
		}
	}

	std::string Sample( int nStage, const std::string &coord )
	{
		char sz[256];
		info.nTexStageMask |= 1u << nStage;
		if( nCube & ( 1u << nStage ) ) snprintf( sz, sizeof(sz), "textureCube(s%d, (%s).xyz)", nStage, coord.c_str() );
		else if( coord.size() == 3 && coord[0] == 'v' && coord[1] == 't' && ( nSigned >> 8 ) & ( 0x111u << nStage ) )
		{
			// D3DTTFF_PROJECTED on this stage (ps 1.x still honours it): divide by w, z or y.
			const char q = ( nSigned >> 8 ) & ( 1u << nStage ) ? 'w' : ( nSigned >> 12 ) & ( 1u << nStage ) ? 'z' : 'y';
			snprintf( sz, sizeof(sz), "texture2D(s%d, (%s).xy / (%s).%c)", nStage, coord.c_str(), coord.c_str(), q );
		}
		else snprintf( sz, sizeof(sz), "texture2D(s%d, (%s).xy)", nStage, coord.c_str() );
		std::string s = sz;
		if( nSigned & ( 1u << nStage ) & 0xFFu ) s = "d3d_signed(" + s + ")";
		return s;
	}

	std::string Coord( int n ) { char sz[16]; snprintf( sz, sizeof(sz), "vt%d", n & 7 ); return sz; }

	bool Run()
	{
		const uint32_t ver = *p++;
		bPixel = ( ver >> 16 ) == 0xFFFF;
		if( !bPixel && ( ver >> 16 ) != 0xFFFE ) return Fail( "bad version token %d", (int)ver );
		nMajor = (int)( ( ver >> 8 ) & 0xFF ); nMinor = (int)( ver & 0xFF );
		if( nMajor != 1 ) return Fail( "shader model %d is not supported", nMajor );
		if( bPixel && nMinor > 3 ) return Fail( "ps_1_%d is not supported", nMinor );
		info.bPixel = bPixel; info.nMajor = nMajor; info.nMinor = nMinor;

		struct Pending { Param d; std::string expr; };
		std::vector<Pending> pend;		// a co-issued pair computes both before writing either
		auto Flush = [&]()
		{
			if( pend.size() == 1 ) body += Assign( pend[0].d, pend[0].expr );
			else
			{
				for( size_t i = 0; i < pend.size(); i++ ) { char sz[64]; snprintf( sz, sizeof(sz), "\tvec4 ci%d = %s;\n", nTemp + (int)i, pend[i].expr.c_str() ); body += sz; }
				for( size_t i = 0; i < pend.size(); i++ ) { char sz[16]; snprintf( sz, sizeof(sz), "ci%d", nTemp + (int)i ); body += Assign( pend[i].d, sz ); }
				nTemp += (int)pend.size();
			}
			pend.clear();
		};

		for( int nGuard = 0; nGuard < 100000; nGuard++ )
		{
			const uint32_t tok = *p++;
			const int op = (int)( tok & 0xFFFF );
			if( op == OP_END ) break;
			if( op == OP_COMMENT ) { p += ( tok >> 16 ) & 0x7FFF; continue; }
			const bool bCoissue = ( tok & ( 1u << 30 ) ) != 0;
			if( !bCoissue && !pend.empty() ) Flush();

			if( op == OP_DCL )
			{
				// D3D9 input declarations (port/compat adds them to the D3D8 shaders): the register
				// number already fixes the semantic (see sm1_glsl.h), so only skip them.
				p += 2;
				continue;
			}
			if( op == OP_DEF )
			{
				Param d{ *p++ };
				float f[4];
				memcpy( f, p, sizeof(f) ); p += 4;
				char sz[160];
				snprintf( sz, sizeof(sz), "const vec4 k%d = vec4(%.9g, %.9g, %.9g, %.9g);\n", d.Num(), f[0], f[1], f[2], f[3] );
				decls += sz;
				if( d.Num() < 96 ) abDef[d.Num()] = true;
				continue;
			}
			const int nSrc = SrcCount( op, bPixel, nMinor );
			if( nSrc == -2 ) return Fail( "unsupported instruction %d", op );
			if( nSrc == -1 ) continue;
			Param d{ *p++ };
			Param s[3];
			for( int i = 0; i < nSrc; i++ ) s[i].tok = *p++;
			if( bPixel && d.Type() == REG_ADDR_TEX ) abTexWritten[d.Num() & 7] = true;

			std::string e;
			const int dn = d.Num();
			switch( op )
			{
			case OP_MOV: e = Src( s[0] ); break;
			case OP_ADD: e = Src( s[0] ) + " + " + Src( s[1] ); break;
			case OP_SUB: e = Src( s[0] ) + " - " + Src( s[1] ); break;
			case OP_MUL: e = Src( s[0] ) + " * " + Src( s[1] ); break;
			case OP_MAD: e = Src( s[0] ) + " * " + Src( s[1] ) + " + " + Src( s[2] ); break;
			case OP_DP3: e = "vec4(dot((" + Src( s[0] ) + ").xyz, (" + Src( s[1] ) + ").xyz))"; break;
			case OP_DP4: e = "vec4(dot(" + Src( s[0] ) + ", " + Src( s[1] ) + "))"; break;
			case OP_MIN: e = "min(" + Src( s[0] ) + ", " + Src( s[1] ) + ")"; break;
			case OP_MAX: e = "max(" + Src( s[0] ) + ", " + Src( s[1] ) + ")"; break;
			case OP_SLT: e = "vec4(lessThan(" + Src( s[0] ) + ", " + Src( s[1] ) + "))"; break;
			case OP_SGE: e = "vec4(greaterThanEqual(" + Src( s[0] ) + ", " + Src( s[1] ) + "))"; break;
			case OP_RCP: e = "vec4(d3d_rcp(" + Scalar( s[0] ) + "))"; break;
			case OP_RSQ: e = "vec4(d3d_rsq(" + Scalar( s[0] ) + "))"; break;
			case OP_EXP: case OP_EXPP: e = "vec4(exp2(" + Scalar( s[0] ) + "))"; break;
			case OP_LOG: case OP_LOGP: e = "vec4(d3d_log(" + Scalar( s[0] ) + "))"; break;
			case OP_FRC: e = "fract(" + Src( s[0] ) + ")"; break;
			case OP_LIT: e = "d3d_lit(" + Src( s[0] ) + ")"; break;
			case OP_DST: e = "d3d_dst(" + Src( s[0] ) + ", " + Src( s[1] ) + ")"; break;
			case OP_LRP: e = "mix(" + Src( s[2] ) + ", " + Src( s[1] ) + ", " + Src( s[0] ) + ")"; break;
			case OP_CND: e = "mix(" + Src( s[2] ) + ", " + Src( s[1] ) + ", vec4(greaterThan(" + Src( s[0] ) + ", vec4(0.5))))"; break;
			case OP_CMP: e = "mix(" + Src( s[2] ) + ", " + Src( s[1] ) + ", vec4(greaterThanEqual(" + Src( s[0] ) + ", vec4(0.0))))"; break;
			case OP_M4x4: case OP_M4x3: case OP_M3x4: case OP_M3x3: case OP_M3x2:
			{
				// Matrix macros: one dot product per row, rows in consecutive registers.
				const bool b4 = op == OP_M4x4 || op == OP_M4x3;
				const int nRows = ( op == OP_M4x4 || op == OP_M3x4 ) ? 4 : ( op == OP_M3x2 ) ? 2 : 3;
				std::string a = Src( s[0] );
				e = "vec4(";
				for( int i = 0; i < 4; i++ )
				{
					if( i ) e += ", ";
					if( i >= nRows ) { e += "0.0"; continue; }
					Param row = s[1];
					row.tok = ( row.tok & ~0x7FFu ) | (uint32_t)( row.Num() + i );
					e += b4 ? "dot(" + a + ", " + Src( row ) + ")" : "dot((" + a + ").xyz, (" + Src( row ) + ").xyz)";
				}
				e += ")";
				break;
			}
			case OP_TEX:
				e = Sample( dn, Coord( dn ) );
				break;
			case OP_TEXCOORD:
				e = "vec4(clamp(" + Coord( dn ) + ".xyz, 0.0, 1.0), 1.0)";
				break;
			case OP_TEXKILL:
				body += "\tif( any(lessThan(" + Coord( dn ) + ".xyz, vec3(0.0))) ) discard;\n";
				continue;
			case OP_TEXBEM: case OP_TEXBEML:
			{
				// u' = u + m00 * du + m10 * dv,  v' = v + m01 * du + m11 * dv
				char sz[512];
				const std::string src = RegName( s[0], false );
				info.nBumpStageMask |= 1u << dn;
				snprintf( sz, sizeof(sz), "vec4(%s.x + u_bumpmat[%d].x * %s.x + u_bumpmat[%d].z * %s.y, %s.y + u_bumpmat[%d].y * %s.x + u_bumpmat[%d].w * %s.y, 0.0, 1.0)",
					Coord( dn ).c_str(), dn, src.c_str(), dn, src.c_str(), Coord( dn ).c_str(), dn, src.c_str(), dn, src.c_str() );
				e = Sample( dn, sz );
				if( op == OP_TEXBEML )		// luminance: scale and offset from the stage (not used by this game)
					e = "(" + e + ")";
				break;
			}
			case OP_TEXREG2AR: e = Sample( dn, "vec4((" + RegName( s[0], false ) + ").wx, 0.0, 1.0)" ); break;
			case OP_TEXREG2GB: e = Sample( dn, "vec4((" + RegName( s[0], false ) + ").yz, 0.0, 1.0)" ); break;
			case OP_TEXM3x2PAD:
			case OP_TEXM3x3PAD:
			{
				// Row dot product kept in a per-register helper, consumed by the closing instruction.
				char sz[160];
				snprintf( sz, sizeof(sz), "\tfloat tm%d = dot(%s.xyz, (%s).xyz);\n", dn, Coord( dn ).c_str(), RegName( s[0], false ).c_str() );
				body += sz;
				continue;
			}
			case OP_TEXM3x2TEX:
			case OP_TEXM3x2DEPTH:
			{
				char sz[256];
				snprintf( sz, sizeof(sz), "vec4(tm%d, dot(%s.xyz, (%s).xyz), 0.0, 1.0)", dn - 1, Coord( dn ).c_str(), RegName( s[0], false ).c_str() );
				e = Sample( dn, sz );
				break;
			}
			case OP_TEXM3x3TEX: case OP_TEXM3x3: case OP_TEXM3x3VSPEC: case OP_TEXM3x3SPEC: case OP_TEXM3x3DIFF:
			{
				char sz[512];
				snprintf( sz, sizeof(sz), "vec3(tm%d, tm%d, dot(%s.xyz, (%s).xyz))", dn - 2, dn - 1, Coord( dn ).c_str(), RegName( s[0], false ).c_str() );
				const std::string n = sz;
				if( op == OP_TEXM3x3 ) { e = "vec4(" + n + ", 1.0)"; break; }
				if( op == OP_TEXM3x3TEX || op == OP_TEXM3x3DIFF ) { e = Sample( dn, "vec4(" + n + ", 1.0)" ); break; }
				std::string eye;
				if( op == OP_TEXM3x3VSPEC )
					snprintf( sz, sizeof(sz), "vec3(%s.w, %s.w, %s.w)", Coord( dn - 2 ).c_str(), Coord( dn - 1 ).c_str(), Coord( dn ).c_str() );
				else
					snprintf( sz, sizeof(sz), "(%s).xyz", Src( s[1] ).c_str() );
				eye = sz;
				body += "\tvec3 nrm" + std::to_string( dn ) + " = " + n + ";\n";
				const std::string nv = "nrm" + std::to_string( dn );
				e = Sample( dn, "vec4(2.0 * " + nv + " * dot(" + nv + ", " + eye + ") / dot(" + nv + ", " + nv + ") - " + eye + ", 1.0)" );
				break;
			}
			case OP_TEXREG2RGB: e = Sample( dn, "vec4((" + RegName( s[0], false ) + ").xyz, 1.0)" ); break;
			case OP_TEXDP3TEX:
				e = Sample( dn, "vec4(dot(" + Coord( dn ) + ".xyz, (" + RegName( s[0], false ) + ").xyz), 0.0, 0.0, 1.0)" );
				break;
			case OP_TEXDP3: e = "vec4(dot(" + Coord( dn ) + ".xyz, (" + RegName( s[0], false ) + ").xyz))"; break;
			case OP_TEXDEPTH: continue;
			case OP_BEM: return Fail( "bem (ps_1_4) is not supported %d", op );
			default: return Fail( "unhandled instruction %d", op );
			}
			pend.push_back( { d, e } );
		}
		if( !pend.empty() ) Flush();
		return true;
	}
};

} // namespace

size_t sm1_TokenCount( const uint32_t *pTokens )
{
	// Walks instruction by instruction like the translator (SM1 tokens carry no lengths).
	const uint32_t *p = pTokens;
	const uint32_t ver = *p++;
	const bool bPixel = ( ver >> 16 ) == 0xFFFF;
	const int nMinor = (int)( ver & 0xFF );
	for( int n = 0; n < 100000; n++ )
	{
		const uint32_t tok = *p++;
		const int op = (int)( tok & 0xFFFF );
		if( op == OP_END ) return (size_t)( p - pTokens );
		if( op == OP_COMMENT ) { p += ( tok >> 16 ) & 0x7FFF; continue; }
		if( op == OP_DEF ) { p += 5; continue; }
		if( op == OP_DCL ) { p += 2; continue; }
		const int nSrc = Translator::SrcCount( op, bPixel, nMinor );
		if( nSrc == -2 ) return 0;
		if( nSrc >= 0 ) p += 1 + nSrc;
	}
	return 0;
}

bool sm1_Translate( const uint32_t *pTokens, uint32_t nCubeMask, uint32_t nSignedMask, std::string *pGlsl, Sm1Info *pInfo, std::string *pError )
{
	Translator t;
	t.p = pTokens;
	t.nCube = nCubeMask;
	t.nSigned = nSignedMask;
	if( !t.Run() )
	{
		if( pError ) *pError = t.err;
		return false;
	}
	std::string s;
	if( !t.bPixel )
	{
		// Only the registers the shader reads (all 96 with relative addressing): vitaGL copies a
		// program's whole uniform block for every draw, so a 96-register array costs 1.5 KB a draw.
		if( getenv( "MA_PORT_GL_FULLVC" ) ) t.info.nMaxConst = 95;
		s += "uniform vec4 vc[" + std::to_string( std::max( t.info.nMaxConst + 1, 1 ) ) + "];\n";
		s += "uniform vec4 u_bgra[4];\nuniform vec4 u_incount[4];\n";
		s += "vec4 d3d_fill( vec4 v, float n ) { return vec4( v.x, n > 1.5 ? v.y : 0.0, n > 2.5 ? v.z : 0.0, n > 3.5 ? v.w : 1.0 ); }\n";
		for( int i = 0; i < 16; i++ ) if( t.info.nInputMask & ( 1u << i ) ) s += "attribute vec4 d3d_in" + std::to_string( i ) + ";\n";
		s += "varying vec4 vd0;\nvarying vec4 vd1;\nvarying vec4 vt0;\nvarying vec4 vt1;\nvarying vec4 vt2;\nvarying vec4 vt3;\n";
		s += "float d3d_rcp( float x ) { return x == 0.0 ? 3.4e38 : 1.0 / x; }\n";
		s += "float d3d_rsq( float x ) { float a = abs(x); return a == 0.0 ? 3.4e38 : inversesqrt(a); }\n";
		s += "float d3d_log( float x ) { float a = abs(x); return a == 0.0 ? -3.4e38 : log2(a); }\n";
		s += "vec4 d3d_lit( vec4 s ) { float d = max(s.x, 0.0); float p = clamp(s.w, -127.9961, 127.9961);\n"
			 "\treturn vec4(1.0, d, (s.x > 0.0 && s.y > 0.0) ? pow(s.y, p) : 0.0, 1.0); }\n";
		s += "vec4 d3d_dst( vec4 a, vec4 b ) { return vec4(1.0, a.y * b.y, a.z, b.w); }\n";
		s += t.decls;
		s += "void d3d_vs( out vec4 d3d_pos, out float d3d_psize ) {\n";
		s += "\tvec4 r0 = vec4(0.0), r1 = vec4(0.0), r2 = vec4(0.0), r3 = vec4(0.0), r4 = vec4(0.0), r5 = vec4(0.0),\n"
			 "\t\tr6 = vec4(0.0), r7 = vec4(0.0), r8 = vec4(0.0), r9 = vec4(0.0), r10 = vec4(0.0), r11 = vec4(0.0);\n";
		for( int i = 0; i < 16; i++ )
			if( t.info.nInputMask & ( 1u << i ) )
			{
				// D3DCOLOR elements arrive as BGRA bytes: u_bgra selects the swizzled copy.
				char sz[160];
				snprintf( sz, sizeof(sz), "\tvec4 v%d = d3d_fill(mix(d3d_in%d, d3d_in%d.zyxw, u_bgra[%d].%c), u_incount[%d].%c);\n", i, i, i, i / 4, "xyzw"[i % 4], i / 4, "xyzw"[i % 4] );
				s += sz;
			}
		s += "\tint a0 = 0;\n\tfloat ofog = 1.0, opts = 1.0;\n";
		s += "\td3d_pos = vec4(0.0, 0.0, 0.0, 1.0);\n\tvd0 = vec4(1.0); vd1 = vec4(0.0);\n";
		s += "\tvt0 = vec4(0.0); vt1 = vec4(0.0); vt2 = vec4(0.0); vt3 = vec4(0.0);\n";
		s += "\tvec4 vt4 = vec4(0.0), vt5 = vec4(0.0), vt6 = vec4(0.0), vt7 = vec4(0.0);\t// oT4-oT7: no pixel shader reads them\n";
		s += t.body;
		s += "\tvd0 = clamp(vd0, 0.0, 1.0); vd1 = clamp(vd1, 0.0, 1.0);\n";
		s += "\td3d_psize = opts;\n}\n";
	}
	else
	{
		s += "uniform vec4 pc[8];\nuniform vec4 u_bumpmat[4];\n";
		for( int i = 0; i < 4; i++ )
			s += std::string( "uniform " ) + ( ( nCubeMask & ( 1u << i ) ) ? "samplerCube" : "sampler2D" ) + " s" + std::to_string( i ) + ";\n";
		s += "varying vec4 vd0;\nvarying vec4 vd1;\nvarying vec4 vt0;\nvarying vec4 vt1;\nvarying vec4 vt2;\nvarying vec4 vt3;\n";
		s += "vec4 d3d_signed( vec4 t ) { return vec4((t.xy * 255.0 - 128.0) / 127.0, t.zw); }\n";
		s += t.decls;
		s += "vec4 d3d_ps() {\n";
		s += "\tvec4 r0 = vec4(0.0), r1 = vec4(0.0);\n\tvec4 t0 = vec4(0.0), t1 = vec4(0.0), t2 = vec4(0.0), t3 = vec4(0.0);\n";
		s += "\tvec4 vcol0 = vd0, vcol1 = vd1;\n";
		s += t.body;
		s += "\treturn r0;\n}\n";
	}
	*pGlsl = s;
	if( pInfo ) *pInfo = t.info;
	return true;
}
