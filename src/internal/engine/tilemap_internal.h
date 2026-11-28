#pragma once

#include "BridgeEngine.h"

struct bapi_tilemap_internal {
	int			   width;
	int			   height;
	int			   tile_width;
	int			   tile_height;
	int			  *tiles;
	uint8_t		  *solid;
	bapi_texture_t tileset;
	int			   columns;
	/* Per-tile wall height for the 2.5D projection. Allocated lazily by
	 * bapi_tilemap_set_tile_height so 2D games never pay for it. */
	float		 *heights;
};
