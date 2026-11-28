#include "BridgeEngine.h"
#include "internal/engine/texture_internal.h"
#include "internal/platform/platform.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define CHECK(condition)                                                                           \
	do {                                                                                           \
		if (!(condition)) {                                                                        \
			fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);                   \
			failures++;                                                                            \
		}                                                                                          \
	} while (0)

static int failures = 0;

/* --- fake platform -------------------------------------------------------- */

typedef struct {
	int			   calls;
	int			   vertices;
	plat_texture_t texture;
} capture_t;

static capture_t					g_capture;
static struct bapi_texture_internal g_tileset;

static plat_renderer_t fake_renderer = (plat_renderer_t)(void *)1;

static void capture_geometry(plat_renderer_t renderer, plat_texture_t texture,
							 const plat_vertex_t *vertices, int vertex_count, const int *indices,
							 int index_count)
{
	(void)renderer;
	(void)vertices;
	(void)indices;
	(void)index_count;
	g_capture.calls++;
	g_capture.vertices += vertex_count;
	g_capture.texture = texture;
}

static plat_texture_t g_white_handle = (plat_texture_t)(void *)0x7777;

static plat_texture_t fake_create_texture(plat_renderer_t renderer, plat_pixel_format_t format,
										  plat_texture_access_t access, int width, int height)
{
	(void)renderer;
	(void)format;
	(void)access;
	(void)width;
	(void)height;
	return g_white_handle;
}

static int fake_update_texture(plat_texture_t texture, const void *pixels, int pitch)
{
	(void)texture;
	(void)pixels;
	(void)pitch;
	return 0;
}

static void fake_destroy_texture(plat_texture_t texture)
{
	(void)texture;
}

static const plat_interface_t g_test_platform = {
	.renderer	  = {.render_geometry_textured = capture_geometry},
	.texture =
		{
			.create_texture	 = fake_create_texture,
			.update_texture	 = fake_update_texture,
			.destroy_texture = fake_destroy_texture,
		},
	.capabilities = 0,
};

plat_renderer_t bapi_internal_get_renderer(void)
{
	return fake_renderer;
}

void bapi_texture_get_size(bapi_texture_t texture, int *width, int *height)
{
	(void)texture;
	if (width) *width = 64;
	if (height) *height = 64;
}

bapi_color_t bapi_color(uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
	bapi_color_t color = {r, g, b, a};
	return color;
}

/* tilemap.c references these two draw entry points. */
void bapi_fill_rect(float x, float y, float w, float h, bapi_color_t color)
{
	(void)x;
	(void)y;
	(void)w;
	(void)h;
	(void)color;
}

void bapi_texture_draw(bapi_texture_t texture, const bapi_texture_draw_t *params)
{
	(void)texture;
	(void)params;
}

/* --- tests ---------------------------------------------------------------- */

static void test_heights(void)
{
	bapi_tilemap_t map = bapi_tilemap_create(4, 3, 16, 16);
	CHECK(map != NULL);

	CHECK(bapi_tilemap_get_tile_height(map, 1, 2) == 0.0f);
	CHECK(bapi_tilemap_set_tile_height(map, 1, 2, 24.0f) == 0);
	CHECK(bapi_tilemap_get_tile_height(map, 1, 2) == 24.0f);
	CHECK(bapi_tilemap_get_tile_height(map, 0, 0) == 0.0f);

	CHECK(bapi_tilemap_set_tile_height(map, -1, 0, 10.0f) == -1);
	CHECK(bapi_tilemap_set_tile_height(map, 4, 0, 10.0f) == -1);
	CHECK(bapi_tilemap_set_tile_height(map, 0, 3, 10.0f) == -1);
	CHECK(bapi_tilemap_set_tile_height(map, 0, 0, -5.0f) == -1);
	CHECK(bapi_tilemap_set_tile_height(map, 0, 0, NAN) == -1);
	CHECK(bapi_tilemap_set_tile_height(NULL, 0, 0, 1.0f) == -1);
	CHECK(bapi_tilemap_get_tile_height(NULL, 0, 0) == 0.0f);
	CHECK(bapi_tilemap_get_tile_height(map, 99, 99) == 0.0f);

	/* heights must not leak into 2D collision */
	bapi_tilemap_set_tile(map, 1, 2, 3, 0);
	CHECK(bapi_tilemap_is_solid(map, 1, 2) == 0);
	bapi_rect_t rect = {16.0f, 32.0f, 8.0f, 8.0f};
	CHECK(bapi_tilemap_collide_rect(map, rect) == 0);

	bapi_tilemap_destroy(map);
}

static void reset_capture(void)
{
	memset(&g_capture, 0, sizeof(g_capture));
}

static void test_draw_without_frame(void)
{
	reset_capture();
	bapi_tilemap_t map = bapi_tilemap_create(2, 2, 16, 16);
	CHECK(map != NULL);
	bapi_tilemap_set_tile(map, 0, 0, 1, 0);

	/* no open 2.5D frame: silently does nothing */
	bapi_tilemap_draw25d(map);
	CHECK(g_capture.calls == 0);
	bapi_tilemap_draw25d(NULL);

	bapi_tilemap_destroy(map);
}

static void test_quad_counts(void)
{
	reset_capture();
	bapi_tilemap_t map = bapi_tilemap_create(2, 2, 16, 16);
	CHECK(map != NULL);
	bapi_tilemap_set_tile(map, 0, 0, 1, 0); /* flat tile -> 1 quad */
	bapi_tilemap_set_tile(map, 1, 0, 2, 1); /* tall tile -> 2 quads */
	CHECK(bapi_tilemap_set_tile_height(map, 1, 0, 32.0f) == 0);

	bapi_camera3_t camera;
	bapi_camera3_init(&camera, 640.0f, 480.0f);
	camera.target = (bapi_vec3_t){16.0f, 16.0f, 0.0f};

	bapi_render25d_begin(&camera);
	bapi_tilemap_draw25d(map);
	bapi_render25d_end();

	bapi_render25d_stats_t stats;
	bapi_render25d_get_stats(&stats);
	CHECK(stats.submitted == 3);
	CHECK(stats.emitted == 3);
	CHECK(g_capture.calls == 1);

	bapi_tilemap_destroy(map);
}

static void test_tileset_uv(void)
{
	reset_capture();
	memset(&g_tileset, 0, sizeof(g_tileset));
	g_tileset.width			   = 64;
	g_tileset.height		   = 64;
	g_tileset.platform_texture = (plat_texture_t)(void *)0x99;

	bapi_tilemap_t map = bapi_tilemap_create(1, 1, 16, 16);
	bapi_tilemap_set_tile(map, 0, 0, 3, 0);
	CHECK(bapi_tilemap_set_tileset(map, (bapi_texture_t)&g_tileset, 4) == 0);

	bapi_camera3_t camera;
	bapi_camera3_init(&camera, 640.0f, 480.0f);
	camera.target = (bapi_vec3_t){8.0f, 8.0f, 0.0f};

	bapi_render25d_begin(&camera);
	bapi_tilemap_draw25d(map);
	bapi_render25d_end();

	CHECK(g_capture.calls == 1);
	CHECK(g_capture.texture == g_tileset.platform_texture);

	bapi_tilemap_destroy(map);
}

static void test_culling(void)
{
	reset_capture();
	bapi_tilemap_t map = bapi_tilemap_create(40, 40, 16, 16);
	bapi_tilemap_set_tile(map, 39, 39, 1, 0);

	bapi_camera3_t camera;
	bapi_camera3_init(&camera, 100.0f, 100.0f);

	bapi_render25d_begin(&camera);
	bapi_tilemap_draw25d(map);
	bapi_render25d_end();

	bapi_render25d_stats_t stats;
	bapi_render25d_get_stats(&stats);
	CHECK(stats.emitted == 0);

	bapi_tilemap_destroy(map);
}

int main(void)
{
	plat_init(&g_test_platform);

	test_heights();
	test_draw_without_frame();
	test_quad_counts();
	test_tileset_uv();
	test_culling();

	if (failures != 0) {
		fprintf(stderr, "tilemap25d tests failed: %d\n", failures);
		return 1;
	}
	printf("tilemap25d tests passed\n");
	return 0;
}
