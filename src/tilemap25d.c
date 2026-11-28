#include "BridgeEngine.h"
#include "internal/bapi_internal.h"
#include "internal/engine/render25d_internal.h"
#include "internal/engine/tilemap_internal.h"

#include <math.h>

/* 2.5D tilemap projection.
 *
 * Flat tiles become ground quads. Tiles with a height produce a top quad on
 * z = height plus a vertical face on their bottom edge; the face joins the
 * object layer so walls occlude sprites by baseline depth.
 */

#define TILE25D_SHADE_LEVELS 6

static void tile25d_palette(int tile_id, bapi_color_t *out)
{
	static const bapi_color_t palette[TILE25D_SHADE_LEVELS] = {
		{92, 148, 252, 255},  {120, 220, 160, 255}, {252, 186, 116, 255},
		{220, 130, 220, 255}, {250, 250, 250, 255}, {140, 140, 160, 255},
	};
	int index = tile_id % TILE25D_SHADE_LEVELS;
	if (index < 0) index += TILE25D_SHADE_LEVELS;
	*out = palette[index];
}

static void tile25d_uv(bapi_tilemap_t map, int tile_id, float *u0, float *v0, float *u1, float *v1)
{
	*u0 = 0.0f;
	*v0 = 0.0f;
	*u1 = 1.0f;
	*v1 = 1.0f;

	if (map->tileset == NULL || map->columns <= 0) return;

	int tex_width  = 1;
	int tex_height = 1;
	bapi_texture_get_size(map->tileset, &tex_width, &tex_height);
	if (tex_width <= 0 || tex_height <= 0) return;

	int cell_width = tex_width / map->columns;
	int rows	   = cell_width > 0 ? tex_height / cell_width : 0;
	if (cell_width <= 0 || rows <= 0) return;

	int column = tile_id % map->columns;
	int row	   = (tile_id / map->columns) % rows;

	*u0 = (float)(column * cell_width) / (float)tex_width;
	*v0 = (float)(row * cell_width) / (float)tex_height;
	*u1 = (float)((column + 1) * cell_width) / (float)tex_width;
	*v1 = (float)((row + 1) * cell_width) / (float)tex_height;
}

static void tile25d_push(bapi_tilemap_t map, bapi_vec3_t corners[4], bapi_rect_t source, int layer,
						 float depth, bapi_color_t tint)
{
	bapi_r25d_item_t item;
	item.texture = map->tileset;
	item.source	 = source;
	item.tint	 = tint;
	item.layer	 = layer;
	item.depth	 = depth;
	for (int i = 0; i < 4; i++) item.corners[i] = corners[i];
	bapi_r25d_push_quad(&item);
}

void bapi_tilemap_draw25d(bapi_tilemap_t map)
{
	if (map == NULL) return;

	float tile_width  = (float)map->tile_width;
	float tile_height = (float)map->tile_height;

	for (int y = 0; y < map->height; y++) {
		float top	 = (float)y * tile_height;
		float bottom = top + tile_height;

		for (int x = 0; x < map->width; x++) {
			int tile_id = map->tiles[(size_t)y * (size_t)map->width + (size_t)x];
			if (tile_id < 0) continue;

			/* Skip tiles whose ground footprint is well outside the viewport. */
			bapi_vec3_t center = {(float)x * tile_width + tile_width * 0.5f,
								  (float)y * tile_height + tile_height * 0.5f, 0.0f};
			if (!bapi_r25d_visible(center, tile_width * 3.0f)) continue;

			float height = map->heights != NULL
							   ? map->heights[(size_t)y * (size_t)map->width + (size_t)x]
							   : 0.0f;
			float left	 = (float)x * tile_width;
			float right	 = left + tile_width;

			float u0, v0, u1, v1;
			tile25d_uv(map, tile_id, &u0, &v0, &u1, &v1);

			bapi_color_t tint;
			if (map->tileset != NULL) {
				tint = (bapi_color_t){255, 255, 255, 255};
			} else {
				tile25d_palette(tile_id, &tint);
			}

			/* Ground quad, either flat on z=0 or the top face of a wall. */
			bapi_vec3_t ground[4] = {
				{left, top, height},
				{right, top, height},
				{right, bottom, height},
				{left, bottom, height},
			};
			tile25d_push(map, ground, (bapi_rect_t){u0, v0, u1 - u0, v1 - v0},
						 BAPI_R25D_LAYER_GROUND, bottom, tint);
		}
	}

	/* Second pass: one vertical face per horizontal run of equal-height tiles.
	 * Per-tile faces would zigzag along a wall because every tile sits at a
	 * different depth; a run shares one near edge and reads as a solid strip. */
	for (int y = 0; y < map->height; y++) {
		int x = 0;
		while (x < map->width) {
			float height  = map->heights != NULL
								? map->heights[(size_t)y * (size_t)map->width + (size_t)x]
								: 0.0f;
			int	  tile_id = map->tiles[(size_t)y * (size_t)map->width + (size_t)x];
			if (height <= 0.0f || tile_id < 0) {
				x++;
				continue;
			}

			int run_end = x;
			while (run_end + 1 < map->width) {
				size_t index = (size_t)y * (size_t)map->width + (size_t)(run_end + 1);
				if (map->tiles[index] < 0 || map->heights == NULL ||
					map->heights[index] != height) {
					break;
				}
				run_end++;
			}

			float top	= (float)y * tile_height;
			float left	= (float)x * tile_width;
			float right = (float)(run_end + 1) * tile_width;

			float u0, v0, u1, v1;
			tile25d_uv(map, tile_id, &u0, &v0, &u1, &v1);

			bapi_color_t tint;
			if (map->tileset != NULL) {
				tint = (bapi_color_t){255, 255, 255, 255};
			} else {
				tile25d_palette(tile_id, &tint);
			}
			bapi_color_t face_tint = tint;
			face_tint.r			   = (uint8_t)(tint.r * 3 / 4);
			face_tint.g			   = (uint8_t)(tint.g * 3 / 4);
			face_tint.b			   = (uint8_t)(tint.b * 3 / 4);

			/* The camera looks from smaller y towards larger y, so the near edge
			 * is `top`; a face on the far edge would cover the top quad. */
			bapi_vec3_t face[4] = {
				{left, top, height},
				{right, top, height},
				{right, top, 0.0f},
				{left, top, 0.0f},
			};
			tile25d_push(map, face, (bapi_rect_t){u0, v0, u1 - u0, v1 - v0}, BAPI_R25D_LAYER_OBJECT,
						 top, face_tint);

			x = run_end + 1;
		}
	}
}
