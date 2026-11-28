#include "BridgeEngine.h"

#include <math.h>
#include <stdio.h>

#define CHECK(condition)                                                                           \
	do {                                                                                           \
		if (!(condition)) {                                                                        \
			fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);                   \
			failures++;                                                                            \
		}                                                                                          \
	} while (0)

#define CHECK_NEAR(actual, expected, tolerance)                                                    \
	do {                                                                                           \
		float a = (actual);                                                                        \
		float e = (expected);                                                                      \
		if (!(fabsf(a - e) <= (tolerance))) {                                                      \
			fprintf(stderr, "FAIL %s:%d: %s = %.6f, expected %.6f\n", __FILE__, __LINE__, #actual, \
					(double)a, (double)e);                                                         \
			failures++;                                                                            \
		}                                                                                          \
	} while (0)

static int failures = 0;

static void check_finite(bapi_vec2_t value, int line)
{
	if (!isfinite(value.x) || !isfinite(value.y)) {
		fprintf(stderr, "FAIL line %d: non-finite vec2 (%.3f, %.3f)\n", line, (double)value.x,
				(double)value.y);
		failures++;
	}
}

static void test_roundtrip(void)
{
	const float		  yaws[]	= {0.0f, 0.7853982f, 1.5707963f, -2.1f};
	const float		  pitches[] = {0.35f, 0.6981317f, 1.2f};
	const float		  zooms[]	= {0.5f, 1.0f, 3.5f};
	const bapi_vec3_t targets[] = {
		{0.0f, 0.0f, 0.0f}, {640.0f, 360.0f, 0.0f}, {-120.0f, 75.0f, 0.0f}};
	const bapi_vec2_t points[] = {
		{0.0f, 0.0f}, {100.0f, -50.0f}, {-333.0f, 721.0f}, {1234.5f, 42.25f}};

	for (size_t yi = 0; yi < sizeof(yaws) / sizeof(yaws[0]); yi++) {
		for (size_t pi = 0; pi < sizeof(pitches) / sizeof(pitches[0]); pi++) {
			for (size_t zi = 0; zi < sizeof(zooms) / sizeof(zooms[0]); zi++) {
				for (size_t ti = 0; ti < sizeof(targets) / sizeof(targets[0]); ti++) {
					bapi_camera3_t camera;
					bapi_camera3_init(&camera, 800.0f, 600.0f);
					camera.yaw	  = yaws[yi];
					camera.pitch  = pitches[pi];
					camera.zoom	  = zooms[zi];
					camera.target = targets[ti];

					for (size_t pt = 0; pt < sizeof(points) / sizeof(points[0]); pt++) {
						bapi_vec3_t world  = {points[pt].x, points[pt].y, 0.0f};
						bapi_vec2_t screen = bapi_camera3_world_to_screen(&camera, world);
						check_finite(screen, __LINE__);

						bapi_vec2_t ground = {0.0f, 0.0f};
						CHECK(bapi_camera3_screen_to_ground(&camera, screen.x, screen.y, &ground) ==
							  0);
						CHECK_NEAR(ground.x, world.x, 1e-2f);
						CHECK_NEAR(ground.y, world.y, 1e-2f);
					}
				}
			}
		}
	}
}

static void test_directions(void)
{
	bapi_camera3_t camera;
	bapi_camera3_init(&camera, 640.0f, 480.0f);
	camera.yaw	  = 0.0f;
	camera.pitch  = 0.7f;
	camera.zoom	  = 1.0f;
	camera.target = (bapi_vec3_t){0.0f, 0.0f, 0.0f};

	bapi_vec2_t center = bapi_camera3_world_to_screen(&camera, (bapi_vec3_t){0.0f, 0.0f, 0.0f});
	CHECK_NEAR(center.x, 320.0f, 1e-3f);
	CHECK_NEAR(center.y, 240.0f, 1e-3f);

	bapi_vec2_t plus_x = bapi_camera3_world_to_screen(&camera, (bapi_vec3_t){10.0f, 0.0f, 0.0f});
	CHECK(plus_x.x > center.x);

	bapi_vec2_t plus_y = bapi_camera3_world_to_screen(&camera, (bapi_vec3_t){0.0f, 10.0f, 0.0f});
	CHECK(plus_y.y < center.y);

	bapi_vec2_t plus_z = bapi_camera3_world_to_screen(&camera, (bapi_vec3_t){0.0f, 0.0f, 10.0f});
	CHECK(plus_z.y < center.y);
	CHECK_NEAR(plus_z.x, center.x, 1e-3f);
}

static void test_yaw_quarter_turn(void)
{
	bapi_camera3_t camera;
	bapi_camera3_init(&camera, 640.0f, 480.0f);
	camera.yaw	 = 1.5707963f;
	camera.pitch = 0.7f;

	bapi_vec2_t center = bapi_camera3_world_to_screen(&camera, (bapi_vec3_t){0.0f, 0.0f, 0.0f});
	bapi_vec2_t plus_y = bapi_camera3_world_to_screen(&camera, (bapi_vec3_t){0.0f, 10.0f, 0.0f});
	bapi_vec2_t plus_x = bapi_camera3_world_to_screen(&camera, (bapi_vec3_t){10.0f, 0.0f, 0.0f});

	CHECK(plus_y.x > center.x);
	CHECK(plus_x.y > center.y);
}

static void test_depth_order(void)
{
	bapi_camera3_t camera;
	bapi_camera3_init(&camera, 640.0f, 480.0f);
	camera.yaw	 = 0.0f;
	camera.pitch = 0.7f;

	bapi_vec3_t forward	   = {0.0f, cosf(0.7f), -sinf(0.7f)};
	float		near_depth = bapi_camera3_depth_of(&camera, (bapi_vec3_t){0.0f, 0.0f, 0.0f});
	float		far_depth  = bapi_camera3_depth_of(
		&camera, (bapi_vec3_t){forward.x * 100.0f, forward.y * 100.0f, forward.z * 100.0f});
	CHECK(far_depth > near_depth);

	bapi_vec3_t view = bapi_camera3_world_to_view(&camera, (bapi_vec3_t){0.0f, 0.0f, 0.0f});
	CHECK_NEAR(view.z, near_depth, 1e-4f);
}

static void test_ray(void)
{
	bapi_camera3_t camera;
	bapi_camera3_init(&camera, 640.0f, 480.0f);
	camera.yaw	 = 0.5f;
	camera.pitch = 0.8f;

	bapi_vec3_t origin, direction;
	bapi_camera3_screen_to_ray(&camera, 100.0f, 50.0f, &origin, &direction);
	float length =
		sqrtf(direction.x * direction.x + direction.y * direction.y + direction.z * direction.z);
	CHECK_NEAR(length, 1.0f, 1e-4f);
	CHECK(direction.z > 0.0f);
	CHECK_NEAR(bapi_camera3_depth_of(&camera, origin), 0.0f, 1e-3f);
}

static void test_robustness(void)
{
	bapi_camera3_t camera;
	bapi_camera3_init(&camera, 0.0f, -10.0f);
	check_finite(bapi_camera3_world_to_screen(&camera, (bapi_vec3_t){1.0f, 2.0f, 3.0f}), __LINE__);

	camera.pitch = 0.0f;
	bapi_vec2_t ground;
	CHECK(bapi_camera3_screen_to_ground(&camera, 10.0f, 10.0f, &ground) == -1);
	CHECK(bapi_get_last_error()[0] != '\0');

	camera.pitch = 1.5707963f;
	CHECK(bapi_camera3_screen_to_ground(&camera, 10.0f, 10.0f, &ground) == 0);

	CHECK(bapi_camera3_screen_to_ground(NULL, 0.0f, 0.0f, &ground) == -1);
	CHECK(bapi_camera3_screen_to_ground(&camera, 0.0f, 0.0f, NULL) == -1);

	bapi_vec2_t null_screen = bapi_camera3_world_to_screen(NULL, (bapi_vec3_t){0.0f, 0.0f, 0.0f});
	CHECK(null_screen.x == 0.0f && null_screen.y == 0.0f);
	CHECK(bapi_camera3_depth_of(NULL, (bapi_vec3_t){0.0f, 0.0f, 0.0f}) == 0.0f);

	bapi_vec3_t origin, direction;
	bapi_camera3_screen_to_ray(NULL, 0.0f, 0.0f, &origin, &direction);
	CHECK(isfinite(origin.x) && isfinite(direction.z));

	bapi_camera3_t defaults;
	bapi_camera3_init(&defaults, 100.0f, 100.0f);
	CHECK_NEAR(defaults.yaw, BAPI_CAMERA3_DEFAULT_YAW, 1e-6f);
	CHECK_NEAR(defaults.pitch, BAPI_CAMERA3_DEFAULT_PITCH, 1e-6f);
	CHECK(defaults.zoom == 1.0f);
}

int main(void)
{
	test_roundtrip();
	test_directions();
	test_yaw_quarter_turn();
	test_depth_order();
	test_ray();
	test_robustness();

	if (failures != 0) {
		fprintf(stderr, "camera3 tests failed: %d\n", failures);
		return 1;
	}
	printf("camera3 tests passed\n");
	return 0;
}
