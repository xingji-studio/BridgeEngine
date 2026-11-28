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
	int			   draw_calls;
	int			   last_vertex_count;
	int			   last_index_count;
	plat_texture_t last_texture;
	float		   first_u;
	float		   first_v;
	unsigned char  first_r;
} capture_t;

static capture_t g_capture;

/* Real texture internals so render25d.c can read platform_texture safely. */
static struct bapi_texture_internal g_textures[8];

static bapi_texture_t texture_at(int index)
{
	g_textures[index].width			   = 64;
	g_textures[index].height		   = 64;
	g_textures[index].platform_texture = (plat_texture_t)(void *)(size_t)(index + 1);
	return (bapi_texture_t)&g_textures[index];
}

static plat_renderer_t fake_renderer = (plat_renderer_t)(void *)1;

static void capture_geometry(plat_renderer_t renderer, plat_texture_t texture,
							 const plat_vertex_t *vertices, int vertex_count, const int *indices,
							 int index_count)
{
	(void)renderer;
	(void)indices;
	g_capture.draw_calls++;
	g_capture.last_vertex_count = vertex_count;
	g_capture.last_index_count	= index_count;
	g_capture.last_texture		= texture;
	if (vertices != NULL && vertex_count > 0) {
		g_capture.first_u = vertices[0].u;
		g_capture.first_v = vertices[0].v;
		g_capture.first_r = vertices[0].r;
	}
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

bapi_color_t bapi_color(uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
	bapi_color_t color = {r, g, b, a};
	return color;
}

/* render25d.c depends on these two engine entry points. */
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

/* --- helpers -------------------------------------------------------------- */

static void reset_capture(void)
{
	memset(&g_capture, 0, sizeof(g_capture));
}

static int approx(float a, float b)
{
	return fabsf(a - b) <= 1e-3f;
}

static void test_sprite_projection(void)
{
	reset_capture();
	bapi_camera3_t camera;
	bapi_camera3_init(&camera, 640.0f, 480.0f);

	bapi_render25d_begin(&camera);
	CHECK(bapi_render25d_sprite(NULL, (bapi_rect_t){0, 0, 16, 16},
								(bapi_vec3_t){100.0f, 200.0f, 0.0f}, 32.0f, 48.0f,
								bapi_color(255, 255, 255, 255)) == 0);
	bapi_render25d_end();

	bapi_render25d_stats_t stats;
	bapi_render25d_get_stats(&stats);
	CHECK(stats.submitted == 1);
	CHECK(stats.emitted == 1);
	CHECK(stats.draw_calls == 1);
	CHECK(g_capture.draw_calls == 1);
	CHECK(g_capture.last_vertex_count == 4);
	CHECK(g_capture.last_index_count == 6);
}

static void test_depth_order(void)
{
	reset_capture();
	bapi_camera3_t camera;
	bapi_camera3_init(&camera, 640.0f, 480.0f);
	camera.yaw	 = 0.0f;
	camera.pitch = 0.7f;

	bapi_render25d_begin(&camera);
	/* larger base.y is farther away, so it must be queued first */
	bapi_render25d_sprite(texture_at(1), (bapi_rect_t){0, 0, 8, 8},
						  (bapi_vec3_t){0.0f, 300.0f, 0.0f}, 16.0f, 16.0f,
						  bapi_color(255, 0, 0, 255));
	bapi_render25d_sprite(texture_at(0), (bapi_rect_t){0, 0, 8, 8},
						  (bapi_vec3_t){0.0f, 100.0f, 0.0f}, 16.0f, 16.0f,
						  bapi_color(0, 255, 0, 255));
	bapi_render25d_end();

	bapi_render25d_stats_t stats;
	bapi_render25d_get_stats(&stats);
	CHECK(stats.emitted == 2);
	/* two different textures -> two draw calls, nearest last */
	CHECK(stats.draw_calls == 2);
	CHECK(g_capture.last_texture == g_textures[0].platform_texture);
	CHECK(g_capture.first_r == 0);
}

static void test_ground_layer_first(void)
{
	reset_capture();
	bapi_camera3_t camera;
	bapi_camera3_init(&camera, 640.0f, 480.0f);

	bapi_render25d_begin(&camera);
	bapi_render25d_sprite(texture_at(2), (bapi_rect_t){0, 0, 8, 8},
						  (bapi_vec3_t){0.0f, -50.0f, 0.0f}, 16.0f, 16.0f,
						  bapi_color(1, 1, 1, 255));
	bapi_render25d_shadow((bapi_vec3_t){0.0f, 50.0f, 0.0f}, 8.0f, bapi_color(0, 0, 0, 128));
	bapi_render25d_end();

	/* the ground-layer shadow must be emitted before the object sprite even
	 * though its depth is much larger */
	CHECK(g_capture.last_texture == g_textures[2].platform_texture);
}

static void test_culling(void)
{
	reset_capture();
	bapi_camera3_t camera;
	bapi_camera3_init(&camera, 200.0f, 200.0f);
	camera.zoom = 1.0f;

	bapi_render25d_begin(&camera);
	bapi_render25d_sprite(NULL, (bapi_rect_t){0, 0, 8, 8},
						  (bapi_vec3_t){100000.0f, 100000.0f, 0.0f}, 16.0f, 16.0f,
						  bapi_color(255, 255, 255, 255));
	bapi_render25d_end();

	bapi_render25d_stats_t stats;
	bapi_render25d_get_stats(&stats);
	CHECK(stats.submitted == 1);
	CHECK(stats.emitted == 0);
	CHECK(g_capture.draw_calls == 0);
}

static void test_texture_grouping(void)
{
	reset_capture();
	bapi_camera3_t camera;
	bapi_camera3_init(&camera, 640.0f, 480.0f);
	camera.yaw	 = 0.0f;
	camera.pitch = 0.7f;

	bapi_texture_t a = texture_at(3);
	bapi_texture_t b = texture_at(4);

	bapi_render25d_begin(&camera);
	bapi_render25d_sprite(a, (bapi_rect_t){0, 0, 8, 8}, (bapi_vec3_t){-40.0f, 100.0f, 0.0f}, 8.0f,
						  8.0f, bapi_color(255, 255, 255, 255));
	bapi_render25d_sprite(a, (bapi_rect_t){0, 0, 8, 8}, (bapi_vec3_t){-20.0f, 110.0f, 0.0f}, 8.0f,
						  8.0f, bapi_color(255, 255, 255, 255));
	bapi_render25d_sprite(b, (bapi_rect_t){0, 0, 8, 8}, (bapi_vec3_t){0.0f, 120.0f, 0.0f}, 8.0f,
						  8.0f, bapi_color(255, 255, 255, 255));
	bapi_render25d_sprite(a, (bapi_rect_t){0, 0, 8, 8}, (bapi_vec3_t){20.0f, 130.0f, 0.0f}, 8.0f,
						  8.0f, bapi_color(255, 255, 255, 255));
	bapi_render25d_end();

	bapi_render25d_stats_t stats;
	bapi_render25d_get_stats(&stats);
	CHECK(stats.emitted == 4);
	/* sorted by depth: a, a, b, a -> 3 runs */
	CHECK(stats.draw_calls == 3);
	CHECK(stats.texture_switches == 2);
}

static void test_stable_tiebreak(void)
{
	reset_capture();
	bapi_camera3_t camera;
	bapi_camera3_init(&camera, 640.0f, 480.0f);

	bapi_render25d_begin(&camera);
	bapi_render25d_sprite(texture_at(0), (bapi_rect_t){0, 0, 8, 8},
						  (bapi_vec3_t){0.0f, 50.0f, 0.0f}, 8.0f, 8.0f, bapi_color(10, 0, 0, 255));
	bapi_render25d_sprite(texture_at(1), (bapi_rect_t){0, 0, 8, 8},
						  (bapi_vec3_t){0.0f, 50.0f, 0.0f}, 8.0f, 8.0f, bapi_color(20, 0, 0, 255));
	bapi_render25d_end();

	CHECK(g_capture.draw_calls == 2);
	/* second sprite keeps insertion order, so its colour is the last emitted */
	CHECK(g_capture.first_r == 20);
}

static void test_ambient_and_fog(void)
{
	reset_capture();
	bapi_camera3_t camera;
	bapi_camera3_init(&camera, 640.0f, 480.0f);
	camera.yaw	 = 0.0f;
	camera.pitch = 0.7f;

	/* ambient multiplies the tint: half red stays half red */
	bapi_render25d_begin(&camera);
	bapi_render25d_set_ambient(bapi_color(128, 255, 255, 255));
	bapi_render25d_sprite(texture_at(0), (bapi_rect_t){0, 0, 8, 8}, (bapi_vec3_t){0.0f, 0.0f, 0.0f},
						  8.0f, 8.0f, bapi_color(200, 100, 50, 255));
	bapi_render25d_end();
	CHECK(g_capture.first_r >= 99 && g_capture.first_r <= 101);

	/* atmosphere resets every frame */
	reset_capture();
	bapi_render25d_begin(&camera);
	bapi_render25d_sprite(texture_at(0), (bapi_rect_t){0, 0, 8, 8}, (bapi_vec3_t){0.0f, 0.0f, 0.0f},
						  8.0f, 8.0f, bapi_color(200, 100, 50, 255));
	bapi_render25d_end();
	CHECK(g_capture.first_r == 200);

	/* fog blends towards the fog colour with depth */
	reset_capture();
	bapi_render25d_begin(&camera);
	bapi_render25d_set_fog(bapi_color(0, 0, 0, 255), 0.0f, 100.0f);
	bapi_render25d_sprite(texture_at(0), (bapi_rect_t){0, 0, 8, 8},
						  (bapi_vec3_t){0.0f, 100.0f, 0.0f}, 8.0f, 8.0f,
						  bapi_color(200, 200, 200, 255));
	bapi_render25d_end();
	/* depth at base.y = 100 is far past fog_far, so it is fully fogged */
	CHECK(g_capture.first_r < 10);

	/* invalid ranges are ignored */
	reset_capture();
	bapi_render25d_begin(&camera);
	bapi_render25d_set_fog(bapi_color(0, 0, 0, 255), 100.0f, 10.0f);
	bapi_render25d_sprite(texture_at(0), (bapi_rect_t){0, 0, 8, 8},
						  (bapi_vec3_t){0.0f, 100.0f, 0.0f}, 8.0f, 8.0f,
						  bapi_color(200, 200, 200, 255));
	bapi_render25d_end();
	CHECK(g_capture.first_r == 200);

	bapi_render25d_clear_atmosphere();
}

static void test_ground_rect(void)
{
	reset_capture();
	bapi_camera3_t camera;
	bapi_camera3_init(&camera, 640.0f, 480.0f);

	CHECK(bapi_render25d_ground_rect((bapi_rect_t){0, 0, 10, 10}, 0.0f,
									 bapi_color(255, 255, 255, 255)) == -1);

	bapi_render25d_begin(&camera);
	CHECK(bapi_render25d_ground_rect((bapi_rect_t){-100, -100, 200, 200}, 0.0f,
									 bapi_color(10, 20, 30, 255)) == 0);
	/* degenerate rects are rejected */
	CHECK(bapi_render25d_ground_rect((bapi_rect_t){0, 0, 0, 10}, 0.0f,
									 bapi_color(1, 1, 1, 255)) == -1);
	bapi_render25d_sprite(texture_at(0), (bapi_rect_t){0, 0, 8, 8}, (bapi_vec3_t){0.0f, 0.0f, 0.0f},
						  8.0f, 8.0f, bapi_color(255, 0, 0, 255));
	bapi_render25d_end();

	/* the floor is the backdrop, so the sprite is emitted last */
	CHECK(g_capture.draw_calls == 2);
	CHECK(g_capture.last_texture == g_textures[0].platform_texture);
}

static void test_frame_lifecycle(void)
{
	reset_capture();
	bapi_camera3_t camera;
	bapi_camera3_init(&camera, 100.0f, 100.0f);

	/* pushes outside a frame are rejected */
	CHECK(bapi_render25d_sprite(NULL, (bapi_rect_t){0, 0, 1, 1}, (bapi_vec3_t){0.0f, 0.0f, 0.0f},
								1.0f, 1.0f, bapi_color(255, 255, 255, 255)) == -1);
	CHECK(bapi_render25d_shadow((bapi_vec3_t){0.0f, 0.0f, 0.0f}, 1.0f, bapi_color(0, 0, 0, 255)) ==
		  -1);

	/* NULL camera leaves no frame open */
	bapi_render25d_begin(NULL);
	CHECK(bapi_render25d_sprite(NULL, (bapi_rect_t){0, 0, 1, 1}, (bapi_vec3_t){0.0f, 0.0f, 0.0f},
								1.0f, 1.0f, bapi_color(255, 255, 255, 255)) == -1);
	bapi_render25d_end();

	bapi_render25d_begin(&camera);
	bapi_render25d_reset();
	CHECK(bapi_render25d_sprite(NULL, (bapi_rect_t){0, 0, 1, 1}, (bapi_vec3_t){0.0f, 0.0f, 0.0f},
								1.0f, 1.0f, bapi_color(255, 255, 255, 255)) == -1);

	/* negative radius shadow is rejected inside an open frame */
	bapi_render25d_begin(&camera);
	CHECK(bapi_render25d_shadow((bapi_vec3_t){0.0f, 0.0f, 0.0f}, -1.0f, bapi_color(0, 0, 0, 255)) ==
		  -1);
	bapi_render25d_end();
}

static void test_uv_passthrough(void)
{
	reset_capture();
	bapi_camera3_t camera;
	bapi_camera3_init(&camera, 640.0f, 480.0f);

	bapi_render25d_begin(&camera);
	bapi_render25d_sprite(texture_at(0), (bapi_rect_t){16.0f, 32.0f, 16.0f, 16.0f},
						  (bapi_vec3_t){0.0f, 0.0f, 0.0f}, 16.0f, 16.0f,
						  bapi_color(255, 255, 255, 255));
	bapi_render25d_end();

	/* texture is reported as 64x64 by the stub */
	CHECK(approx(g_capture.first_u, 16.0f / 64.0f));
	CHECK(approx(g_capture.first_v, 32.0f / 64.0f));
}

static void test_no_platform(void)
{
	reset_capture();
	bapi_camera3_t camera;
	bapi_camera3_init(&camera, 100.0f, 100.0f);

	plat_shutdown();
	bapi_render25d_begin(&camera);
	CHECK(bapi_render25d_sprite(NULL, (bapi_rect_t){0, 0, 4, 4}, (bapi_vec3_t){0.0f, 0.0f, 0.0f},
								4.0f, 4.0f, bapi_color(255, 255, 255, 255)) == 0);
	bapi_render25d_end();

	bapi_render25d_stats_t stats;
	bapi_render25d_get_stats(&stats);
	CHECK(stats.emitted == 1);
	CHECK(g_capture.draw_calls == 0);

	/* restore the fake platform for any later case */
	plat_init(&g_test_platform);
}

int main(void)
{
	plat_init(&g_test_platform);

	test_sprite_projection();
	test_depth_order();
	test_ground_layer_first();
	test_culling();
	test_texture_grouping();
	test_stable_tiebreak();
	test_ground_rect();
	test_ambient_and_fog();
	test_frame_lifecycle();
	test_uv_passthrough();
	test_no_platform();

	if (failures != 0) {
		fprintf(stderr, "render25d tests failed: %d\n", failures);
		return 1;
	}
	printf("render25d tests passed\n");
	return 0;
}
