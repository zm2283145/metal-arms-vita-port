// pc_textures_null.cpp - texture replacement (port/pc_textures.cpp) is Windows-only for now: it reads
// PNG/JPG/BMP through WIC. The POSIX builds keep the game's own textures.
#include "pc_textures.h"

BOOL pctextures_Apply( FTexInfo_t *pTexInfo, void **ppPixels, u32 *pnBytes )
{
	(void)pTexInfo; (void)ppPixels; (void)pnBytes;
	return FALSE;
}
