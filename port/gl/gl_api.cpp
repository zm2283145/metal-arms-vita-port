// gl_api.cpp - loads the OpenGL entry points listed in gl_api.h.
#include "gl_api.h"

#define GL_API_DEFINE( ret, name, args ) PFN_##name name##_;
GL_API_FUNCS( GL_API_DEFINE, GL_API_DEFINE )
#undef GL_API_DEFINE

bool glapi_Load( void *(*pfnGetProc)( const char *pszName ), const char **ppszMissing )
{
	bool bOk = true;
#define GL_API_REQ( ret, name, args ) \
	name##_ = (PFN_##name)pfnGetProc( #name ); \
	if( !name##_ ) { name##_ = (PFN_##name)pfnGetProc( #name "EXT" ); } \
	if( !name##_ && bOk ) { bOk = false; if( ppszMissing ) *ppszMissing = #name; }
#define GL_API_OPT( ret, name, args ) name##_ = (PFN_##name)pfnGetProc( #name );
	GL_API_FUNCS( GL_API_REQ, GL_API_OPT )
#undef GL_API_REQ
#undef GL_API_OPT
	return bOk;
}
