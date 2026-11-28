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

static int failures = 0;

static int near(float a, float b, float tolerance)
{
	return fabsf(a - b) <= tolerance;
}

static void test_snap_and_get(void)
{
	bapi_camera3_controller_t controller = bapi_camera3_controller_create(640.0f, 480.0f);
	CHECK(controller != NULL);

	bapi_camera3_controller_snap(controller, 100.0f, 200.0f);

	bapi_camera3_t camera;
	bapi_camera3_controller_get(controller, &camera);
	CHECK(near(camera.target.x, 100.0f, 1e-4f));
	CHECK(near(camera.target.y, 200.0f, 1e-4f));
	CHECK(near(camera.yaw, BAPI_CAMERA3_DEFAULT_YAW, 1e-6f));
	CHECK(near(camera.pitch, BAPI_CAMERA3_DEFAULT_PITCH, 1e-6f));

	bapi_camera3_controller_destroy(controller);
}

static void test_first_update_snaps(void)
{
	bapi_camera3_controller_t controller = bapi_camera3_controller_create(320.0f, 240.0f);
	CHECK(bapi_camera3_controller_update(controller, 0.016f, 50.0f, 60.0f) == 0);

	bapi_camera3_t camera;
	bapi_camera3_controller_get(controller, &camera);
	CHECK(near(camera.target.x, 50.0f, 1e-4f));
	CHECK(near(camera.target.y, 60.0f, 1e-4f));

	bapi_camera3_controller_destroy(controller);
}

static void test_smoothing_converges(void)
{
	bapi_camera3_controller_t controller = bapi_camera3_controller_create(320.0f, 240.0f);
	bapi_camera3_controller_snap(controller, 0.0f, 0.0f);

	bapi_camera3_controller_update(controller, 1.0f / 60.0f, 100.0f, 0.0f);
	bapi_camera3_t camera;
	bapi_camera3_controller_get(controller, &camera);
	CHECK(camera.target.x > 0.0f);
	CHECK(camera.target.x < 100.0f);

	for (int i = 0; i < 240; i++)
		bapi_camera3_controller_update(controller, 1.0f / 60.0f, 100.0f, 0.0f);
	bapi_camera3_controller_get(controller, &camera);
	CHECK(near(camera.target.x, 100.0f, 1e-2f));

	bapi_camera3_controller_destroy(controller);
}

static void test_bounds_clamp(void)
{
	bapi_camera3_controller_t controller = bapi_camera3_controller_create(320.0f, 240.0f);
	bapi_camera3_controller_set_bounds(controller, (bapi_rect_t){0.0f, 0.0f, 500.0f, 400.0f});
	bapi_camera3_controller_snap(controller, 900.0f, -100.0f);

	bapi_camera3_t camera;
	bapi_camera3_controller_get(controller, &camera);
	CHECK(near(camera.target.x, 500.0f, 1e-4f));
	CHECK(near(camera.target.y, 0.0f, 1e-4f));

	bapi_camera3_controller_destroy(controller);
}

static void test_zoom(void)
{
	bapi_camera3_controller_t controller = bapi_camera3_controller_create(320.0f, 240.0f);
	bapi_camera3_controller_set_zoom(controller, 2.5f);

	bapi_camera3_t camera;
	bapi_camera3_controller_get(controller, &camera);
	CHECK(near(camera.zoom, 2.5f, 1e-6f));

	bapi_camera3_controller_set_zoom(controller, -1.0f);
	bapi_camera3_controller_set_zoom(controller, NAN);
	bapi_camera3_controller_get(controller, &camera);
	CHECK(near(camera.zoom, 2.5f, 1e-6f));

	bapi_camera3_controller_destroy(controller);
}

static void test_null_safety(void)
{
	bapi_camera3_controller_destroy(NULL);
	bapi_camera3_controller_set_bounds(NULL, (bapi_rect_t){0, 0, 1, 1});
	bapi_camera3_controller_set_zoom(NULL, 1.0f);
	bapi_camera3_controller_snap(NULL, 0.0f, 0.0f);
	CHECK(bapi_camera3_controller_update(NULL, 0.016f, 0.0f, 0.0f) == -1);

	bapi_camera3_t camera;
	bapi_camera3_controller_get(NULL, &camera);
	CHECK(camera.zoom == 1.0f);
	bapi_camera3_controller_get(NULL, NULL);

	bapi_camera3_controller_t controller = bapi_camera3_controller_create(10.0f, 10.0f);
	CHECK(bapi_camera3_controller_update(controller, 0.016f, NAN, 0.0f) == -1);
	bapi_camera3_controller_destroy(controller);
}

int main(void)
{
	test_snap_and_get();
	test_first_update_snaps();
	test_smoothing_converges();
	test_bounds_clamp();
	test_zoom();
	test_null_safety();

	if (failures != 0) {
		fprintf(stderr, "camera3 controller tests failed: %d\n", failures);
		return 1;
	}
	printf("camera3 controller tests passed\n");
	return 0;
}
