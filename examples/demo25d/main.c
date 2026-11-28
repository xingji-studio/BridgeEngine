/*
 * BridgeEngine 2.5D demo.
 *
 * A single-room showcase for the orthographic 2.5D pipeline: tilemap height,
 * baseline depth sorting, wall occlusion, ground shadows, ambient light and
 * distance fog. Gameplay stays on the (x, y) plane; z is height only.
 */

#include "BridgeEngine.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define MAP_WIDTH	  48
#define MAP_HEIGHT	  36
#define TILE_SIZE	  32
#define WINDOW_WIDTH  1280
#define WINDOW_HEIGHT 720

#define PLAYER_HALF_WIDTH 9.0f
#define PLAYER_HEIGHT	  32.0f
#define PLAYER_SPEED	  190.0f
#define GRAVITY			  1500.0f
#define JUMP_SPEED		  520.0f
#define WALL_HEIGHT		  72.0f
#define PILLAR_HEIGHT	  104.0f

#define GEM_COUNT 7

typedef struct {
	float x;
	float y;
	float phase;
} gem_t;

typedef struct {
	bapi_tilemap_t			  map;
	bapi_texture_t			  tiles;
	bapi_texture_t			  hero;
	bapi_texture_t			  gem;
	bapi_camera3_controller_t camera;
	float					  player_x;
	float					  player_y;
	float					  player_z;
	float					  velocity_z;
	int						  grounded;
	float					  yaw;
	float					  pitch;
	float					  zoom;
	int						  atmosphere;
	float					  elapsed;
	int						  collected;
	gem_t					  gems[GEM_COUNT];
} demo_t;

static int report_error(const char *message)
{
	fprintf(stderr, "%s: %s\n", message, bapi_get_last_error());
	return 1;
}

/* --- level ---------------------------------------------------------------- */

static void build_level(bapi_tilemap_t map)
{
	for (int y = 0; y < MAP_HEIGHT; y++) {
		for (int x = 0; x < MAP_WIDTH; x++) {
			/* Alternating floor tiles make the projected grid readable. */
			bapi_tilemap_set_tile(map, x, y, ((x + y) & 1) ? 4 : 0, 0);
		}
	}

	for (int x = 0; x < MAP_WIDTH; x++) {
		bapi_tilemap_set_tile(map, x, 0, 1, 1);
		bapi_tilemap_set_tile(map, x, MAP_HEIGHT - 1, 1, 1);
		bapi_tilemap_set_tile_height(map, x, 0, WALL_HEIGHT);
		bapi_tilemap_set_tile_height(map, x, MAP_HEIGHT - 1, WALL_HEIGHT);
	}
	for (int y = 0; y < MAP_HEIGHT; y++) {
		bapi_tilemap_set_tile(map, 0, y, 1, 1);
		bapi_tilemap_set_tile(map, MAP_WIDTH - 1, y, 1, 1);
		bapi_tilemap_set_tile_height(map, 0, y, WALL_HEIGHT);
		bapi_tilemap_set_tile_height(map, MAP_WIDTH - 1, y, WALL_HEIGHT);
	}

	/* Pillars: 2x2 blocks that occlude whatever walks behind them. */
	const int pillar_x[] = {8, 20, 32, 40, 14, 26};
	const int pillar_y[] = {7, 7, 7, 7, 24, 24};
	for (int i = 0; i < 6; i++) {
		for (int dy = 0; dy < 2; dy++) {
			for (int dx = 0; dx < 2; dx++) {
				int x = pillar_x[i] + dx;
				int y = pillar_y[i] + dy;
				bapi_tilemap_set_tile(map, x, y, 3, 1);
				bapi_tilemap_set_tile_height(map, x, y, PILLAR_HEIGHT);
			}
		}
	}

	/* Two long inner walls, offset so the camera sees both faces. */
	for (int x = 6; x < 18; x++) {
		bapi_tilemap_set_tile(map, x, 14, 1, 1);
		bapi_tilemap_set_tile_height(map, x, 14, WALL_HEIGHT);
	}
	for (int x = 28; x < 42; x++) {
		bapi_tilemap_set_tile(map, x, 22, 1, 1);
		bapi_tilemap_set_tile_height(map, x, 22, WALL_HEIGHT);
	}
}

static void place_gems(demo_t *demo)
{
	const float positions[GEM_COUNT][2] = {
		{6.0f, 5.0f},	{17.0f, 4.0f},	{29.0f, 6.0f},	{43.0f, 9.0f},
		{10.0f, 27.0f}, {24.0f, 30.0f}, {37.0f, 29.0f},
	};
	for (int i = 0; i < GEM_COUNT; i++) {
		demo->gems[i].x		= (positions[i][0] + 0.5f) * TILE_SIZE;
		demo->gems[i].y		= (positions[i][1] + 0.5f) * TILE_SIZE;
		demo->gems[i].phase = (float)i * 0.9f;
	}
}

/* --- setup ---------------------------------------------------------------- */

static int find_asset(const char *path, const char *fallback, char *out, size_t size)
{
	FILE *file = fopen(path, "rb");
	if (file != NULL) {
		fclose(file);
		snprintf(out, size, "%s", path);
		return 0;
	}
	file = fopen(fallback, "rb");
	if (file == NULL) return -1;
	fclose(file);
	snprintf(out, size, "%s", fallback);
	return 0;
}

static int init_demo(demo_t *demo)
{
	memset(demo, 0, sizeof(*demo));

	char path[512];
	if (find_asset("assets/demo25d/tiles.png", "examples/assets/demo25d/tiles.png", path,
				   sizeof(path)) != 0) {
		return report_error("missing demo tileset");
	}
	demo->tiles = bapi_texture_load(path);
	if (demo->tiles == NULL) return report_error("failed to load tileset");

	if (find_asset("assets/demo25d/hero.png", "examples/assets/demo25d/hero.png", path,
				   sizeof(path)) != 0) {
		return report_error("missing hero sprite");
	}
	demo->hero = bapi_texture_load(path);
	if (demo->hero == NULL) return report_error("failed to load hero");

	if (find_asset("assets/demo25d/gem.png", "examples/assets/demo25d/gem.png", path,
				   sizeof(path)) != 0) {
		return report_error("missing gem sprite");
	}
	demo->gem = bapi_texture_load(path);
	if (demo->gem == NULL) return report_error("failed to load gem");

	demo->map = bapi_tilemap_create(MAP_WIDTH, MAP_HEIGHT, TILE_SIZE, TILE_SIZE);
	if (demo->map == NULL) return report_error("failed to create tilemap");
	build_level(demo->map);
	bapi_tilemap_set_tileset(demo->map, demo->tiles, 5);
	place_gems(demo);

	demo->player_x = 24.0f * TILE_SIZE;
	demo->player_y = 18.0f * TILE_SIZE;

	demo->camera = bapi_camera3_controller_create((float)WINDOW_WIDTH, (float)WINDOW_HEIGHT);
	if (demo->camera == NULL) return report_error("failed to create camera");
	bapi_camera3_controller_set_zoom(demo->camera, 1.4f);
	bapi_camera3_controller_set_bounds(
		demo->camera,
		(bapi_rect_t){0.0f, 0.0f, (float)(MAP_WIDTH * TILE_SIZE), (float)(MAP_HEIGHT * TILE_SIZE)});
	bapi_camera3_controller_snap(demo->camera, demo->player_x, demo->player_y);

	bapi_camera3_t camera;
	bapi_camera3_controller_get(demo->camera, &camera);
	demo->yaw	= camera.yaw;
	demo->pitch = camera.pitch;
	demo->zoom	= camera.zoom;

	demo->atmosphere = 0;
	return 0;
}

static void destroy_demo(demo_t *demo)
{
	bapi_texture_destroy(demo->tiles);
	bapi_texture_destroy(demo->hero);
	bapi_texture_destroy(demo->gem);
	bapi_tilemap_destroy(demo->map);
	bapi_camera3_controller_destroy(demo->camera);
	memset(demo, 0, sizeof(*demo));
}

/* --- update --------------------------------------------------------------- */

static float approach(float value, float target, float step)
{
	if (value < target) {
		value += step;
		if (value > target) value = target;
	} else if (value > target) {
		value -= step;
		if (value < target) value = target;
	}
	return value;
}

static void update_player(demo_t *demo, float dt)
{
	float dx = 0.0f;
	float dy = 0.0f;
	if (bapi_is_key_down('a')) dx -= 1.0f;
	if (bapi_is_key_down('d')) dx += 1.0f;
	if (bapi_is_key_down('w')) dy -= 1.0f;
	if (bapi_is_key_down('s')) dy += 1.0f;

	float length = sqrtf(dx * dx + dy * dy);
	if (length > 0.0f) {
		dx /= length;
		dy /= length;
	}

	bapi_rect_t body  = {demo->player_x - PLAYER_HALF_WIDTH, demo->player_y - PLAYER_HALF_WIDTH,
						 PLAYER_HALF_WIDTH * 2.0f, PLAYER_HALF_WIDTH * 2.0f};
	bapi_vec2_t delta = {dx * PLAYER_SPEED * dt, dy * PLAYER_SPEED * dt};
	bapi_tilemap_move_rect(demo->map, &body, delta);
	demo->player_x = body.x + PLAYER_HALF_WIDTH;
	demo->player_y = body.y + PLAYER_HALF_WIDTH;

	if (bapi_is_key_down(KEY_SPACE) && demo->grounded) {
		demo->velocity_z = JUMP_SPEED;
		demo->grounded	 = 0;
	}

	demo->velocity_z -= GRAVITY * dt;
	demo->player_z += demo->velocity_z * dt;
	if (demo->player_z <= 0.0f) {
		demo->player_z	 = 0.0f;
		demo->velocity_z = 0.0f;
		demo->grounded	 = 1;
	}
}

static void update_camera(demo_t *demo, float dt)
{
	float yaw_step	 = 1.6f * dt;
	float pitch_step = 1.0f * dt;

	if (bapi_is_key_down('q')) demo->yaw -= yaw_step;
	if (bapi_is_key_down('e')) demo->yaw += yaw_step;
	if (bapi_is_key_down('z')) demo->pitch += pitch_step;
	if (bapi_is_key_down('x')) demo->pitch -= pitch_step;

	if (bapi_is_key_down('r')) demo->zoom = approach(demo->zoom, 2.6f, 1.8f * dt);
	if (bapi_is_key_down('f')) demo->zoom = approach(demo->zoom, 1.0f, 1.8f * dt);

	if (demo->pitch < 0.20f) demo->pitch = 0.20f;
	if (demo->pitch > 1.45f) demo->pitch = 1.45f;
	if (demo->zoom < 0.6f) demo->zoom = 0.6f;
	if (demo->zoom > 3.2f) demo->zoom = 3.2f;

	bapi_camera3_controller_set_zoom(demo->camera, demo->zoom);
	bapi_camera3_controller_update(demo->camera, dt, demo->player_x, demo->player_y);
}

static void apply_look(demo_t *demo, bapi_camera3_t *camera)
{
	bapi_camera3_controller_get(demo->camera, camera);
	camera->yaw	  = demo->yaw;
	camera->pitch = demo->pitch;
	camera->zoom  = demo->zoom;
}

/* --- draw ----------------------------------------------------------------- */

static void draw_gems(demo_t *demo)
{
	for (int i = 0; i < GEM_COUNT; i++) {
		if (demo->gems[i].phase < 0.0f) continue; /* collected */
		float		bob	 = sinf(demo->elapsed * 2.2f + demo->gems[i].phase) * 4.0f;
		float		z	 = 16.0f + bob;
		bapi_vec3_t base = {demo->gems[i].x, demo->gems[i].y, 0.0f};

		bapi_render25d_shadow(base, 7.0f, bapi_color(0, 0, 0, 70));
		bapi_render25d_sprite(demo->gem, (bapi_rect_t){0.0f, 0.0f, 16.0f, 24.0f},
							  (bapi_vec3_t){base.x, base.y, z}, 16.0f, 24.0f,
							  bapi_color(255, 255, 255, 255));
	}
}

static void draw_player(demo_t *demo)
{
	bapi_vec3_t base		 = {demo->player_x, demo->player_y, demo->player_z};
	float		shadow_scale = 1.0f - demo->player_z / 260.0f;
	if (shadow_scale < 0.45f) shadow_scale = 0.45f;

	bapi_render25d_shadow((bapi_vec3_t){base.x, base.y, 0.0f}, 11.0f * shadow_scale,
						  bapi_color(0, 0, 0, 110));
	bapi_render25d_sprite(demo->hero, (bapi_rect_t){0.0f, 0.0f, 24.0f, 32.0f}, base, 24.0f,
						  PLAYER_HEIGHT, bapi_color(255, 255, 255, 255));
}

static void set_atmosphere(demo_t *demo)
{
	switch (demo->atmosphere) {
	case 0: /* daylight */
		bapi_render25d_set_ambient(bapi_color(255, 255, 255, 255));
		bapi_render25d_set_fog(bapi_color(92, 110, 140, 255), 1500.0f, 4200.0f);
		break;
	case 1: /* dusk */
		bapi_render25d_set_ambient(bapi_color(255, 196, 156, 255));
		bapi_render25d_set_fog(bapi_color(120, 74, 86, 255), 1200.0f, 3400.0f);
		break;
	default: /* night */
		bapi_render25d_set_ambient(bapi_color(140, 156, 210, 255));
		bapi_render25d_set_fog(bapi_color(26, 32, 56, 255), 900.0f, 2800.0f);
		break;
	}
}

static int g_show_hud = 1;

/* The HUD carries values that change every frame (FPS, positions). Rebuilding
 * those textures 60x/second churns the text cache for no visible benefit, so the
 * strings refresh a few times per second instead. */
#define HUD_REFRESH_INTERVAL 0.2f

static void update_hud(demo_t *demo)
{
	if (!g_show_hud) return;

	/* Regenerate the strings a few times per second: drawing them every frame is
	 * cheap because the text cache reuses the textures, but rebuilding them at
	 * 60 Hz churns the cache for no visible benefit. */
	static char	 lines[6][128];
	static float next_refresh = 0.0f;
	static int	 initialised  = 0;

	if (!initialised || demo->elapsed >= next_refresh) {
		initialised	 = 1;
		next_refresh = demo->elapsed + HUD_REFRESH_INTERVAL;

		bapi_render25d_stats_t stats;
		bapi_render25d_get_stats(&stats);

		snprintf(lines[0], sizeof(lines[0]), "2.5D DEMO   FPS %.0f", bapi_get_fps());
		snprintf(lines[1], sizeof(lines[1]), "quads %d/%d  draw calls %d  switches %d",
				 stats.emitted, stats.submitted, stats.draw_calls, stats.texture_switches);
		snprintf(lines[2], sizeof(lines[2]), "hero (%.0f, %.0f, %.0f)  gems %d/%d", demo->player_x,
				 demo->player_y, demo->player_z, demo->collected, GEM_COUNT);
		snprintf(lines[3], sizeof(lines[3]), "yaw %.2f  pitch %.2f  zoom %.2f", demo->yaw,
				 demo->pitch, demo->zoom);
		snprintf(lines[4], sizeof(lines[4]), "atmosphere %s  renderer %s (%s)  vsync %d",
				 demo->atmosphere == 0	 ? "day"
				 : demo->atmosphere == 1 ? "dusk"
										 : "night",
				 bapi_engine_get_renderer_backend() == BAPI_RENDERER_VULKAN ? "vulkan" : "sdl",
				 bapi_engine_get_renderer_name(), bapi_get_vsync());
		lines[5][0] = '\0';
	}

	bapi_draw_text(lines[0], 20.0f, 16.0f, 20.0f, bapi_color(255, 255, 255, 255));
	bapi_draw_text(lines[1], 20.0f, 44.0f, 14.0f, bapi_color(150, 200, 255, 255));
	bapi_draw_text(lines[2], 20.0f, 64.0f, 14.0f, bapi_color(180, 255, 190, 255));
	bapi_draw_text(lines[3], 20.0f, 84.0f, 14.0f, bapi_color(255, 220, 140, 255));
	bapi_draw_text(lines[4], 20.0f, 104.0f, 14.0f, bapi_color(200, 200, 200, 255));
	bapi_draw_text("WASD move   SPACE jump   Q/E yaw   Z/X pitch   R/F zoom   1/2/3 light", 20.0f,
				   (float)WINDOW_HEIGHT - 32.0f, 14.0f, bapi_color(170, 176, 190, 255));
}

static void render_demo(demo_t *demo)
{
	bapi_set_render_color(bapi_color(9, 11, 18, 255));
	bapi_render_clear();

	bapi_camera3_t camera;
	apply_look(demo, &camera);

	bapi_render25d_begin(&camera);
	set_atmosphere(demo);

	/* Backdrop larger than the room so the void reads as space, not a bug. */
	bapi_render25d_ground_rect((bapi_rect_t){-TILE_SIZE * 4.0f, -TILE_SIZE * 4.0f,
											 (MAP_WIDTH + 8) * (float)TILE_SIZE,
											 (MAP_HEIGHT + 8) * (float)TILE_SIZE},
							   0.0f, bapi_color(16, 19, 28, 255));

	bapi_tilemap_draw25d(demo->map);
	draw_gems(demo);
	draw_player(demo);
	bapi_render25d_end();

	update_hud(demo);
}

/* --- loop ----------------------------------------------------------------- */

int main(int argc, char **argv)
{
	/* The SDL_Renderer path is the stable default here; pass --vulkan to try the
	 * SDL_GPU backend (it currently presents unstably on some drivers). */
	bapi_renderer_backend_t backend	 = BAPI_RENDERER_SDL;
	int						vsync	 = 1;
	int						show_hud = 1;
	for (int i = 1; i < argc; i++) {
		if (strcmp(argv[i], "--sdl") == 0) backend = BAPI_RENDERER_SDL;
		if (strcmp(argv[i], "--vulkan") == 0) backend = BAPI_RENDERER_VULKAN;
		if (strcmp(argv[i], "--no-vsync") == 0) vsync = 0;
		if (strcmp(argv[i], "--no-hud") == 0) show_hud = 0;
	}

	BAPI_LOG_INIT_DEFAULT();
	if (bapi_engine_init_ex("BridgeEngine 2.5D", WINDOW_WIDTH, WINDOW_HEIGHT, backend) != 0) {
		fprintf(stderr, "engine init failed: %s\n", bapi_get_last_error());
		return 1;
	}
	bapi_set_target_fps(60);
	/* Without vsync a compositor shows torn frames as flicker. */
	bapi_set_vsync(vsync);
	g_show_hud = show_hud;
	bapi_input_init();
	bapi_text_init();

	demo_t demo;
	if (init_demo(&demo) != 0) {
		bapi_engine_quit();
		return 1;
	}

	int running = 1;
	while (running) {
		bapi_frame_begin();
		bapi_input_update();

		bapi_event_t event;
		while (bapi_poll_event(&event)) {
			int type = bapi_event_get_type(&event);
			bapi_input_handle_event(&event);
			bapi_mouse_handle_event(&event);
			if (type == BAPI_EVENT_QUIT) running = 0;
			if (type == BAPI_EVENT_KEY_DOWN) {
				uint8_t key = bapi_event_get_key_code(&event);
				if (key == KEY_ESC) running = 0;
				if (key == '1') demo.atmosphere = 0;
				if (key == '2') demo.atmosphere = 1;
				if (key == '3') demo.atmosphere = 2;
			}
		}

		float dt = bapi_get_delta_time();
		if (dt > 0.1f) dt = 0.1f;
		demo.elapsed += dt;

		int steps = bapi_frame_steps(1.0f / 60.0f, 4);
		for (int i = 0; i < steps; i++) {
			update_player(&demo, 1.0f / 60.0f);
		}
		update_camera(&demo, dt);
		render_demo(&demo);
		bapi_frame_end();
		bapi_frame_end();
	}

	destroy_demo(&demo);
	bapi_engine_quit();
	return 0;
}
