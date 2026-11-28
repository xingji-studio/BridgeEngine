#include "BridgeEngine.h"
#include "internal/bapi_internal.h"

#include <math.h>
#include <stdlib.h>

/* 2.5D follow camera.
 *
 * Keeps a fixed yaw/pitch and only moves `target` across the ground plane, so
 * the isometric look never changes while the player moves. Smoothing is
 * delta-time based: factor = min(smoothing * dt, 1).
 */

#define CAMERA3_CONTROLLER_DEFAULT_SMOOTHING 8.0f

struct bapi_camera3_controller_internal {
	bapi_camera3_t camera;
	bapi_rect_t	   bounds;
	int			   has_bounds;
	float		   smoothing;
	float		   focus_x;
	float		   focus_y;
	int			   initialized;
};

static float controller_clamp(float value, float minimum, float maximum)
{
	if (value < minimum) return minimum;
	if (value > maximum) return maximum;
	return value;
}

static void controller_apply(bapi_camera3_controller_t controller)
{
	float x = controller->focus_x;
	float y = controller->focus_y;

	if (controller->has_bounds) {
		float min_x = controller->bounds.x;
		float max_x = controller->bounds.x + controller->bounds.w;
		float min_y = controller->bounds.y;
		float max_y = controller->bounds.y + controller->bounds.h;
		if (max_x >= min_x) x = controller_clamp(x, min_x, max_x);
		if (max_y >= min_y) y = controller_clamp(y, min_y, max_y);
	}
	controller->camera.target = (bapi_vec3_t){x, y, controller->camera.target.z};
}

bapi_camera3_controller_t bapi_camera3_controller_create(float viewport_width,
														 float viewport_height)
{
	bapi_camera3_controller_t controller =
		(bapi_camera3_controller_t)calloc(1, sizeof(*controller));
	if (controller == NULL) {
		bapi_set_last_error("camera3_controller_create: out of memory");
		return NULL;
	}
	bapi_camera3_init(&controller->camera, viewport_width, viewport_height);
	controller->smoothing = CAMERA3_CONTROLLER_DEFAULT_SMOOTHING;
	return controller;
}

void bapi_camera3_controller_destroy(bapi_camera3_controller_t controller)
{
	free(controller);
}

void bapi_camera3_controller_set_bounds(bapi_camera3_controller_t controller, bapi_rect_t bounds)
{
	if (controller == NULL) return;
	controller->bounds	   = bounds;
	controller->has_bounds = 1;
}

void bapi_camera3_controller_set_zoom(bapi_camera3_controller_t controller, float zoom)
{
	if (controller == NULL || !(zoom > 0.0f) || !isfinite(zoom)) return;
	controller->camera.zoom = zoom;
}

void bapi_camera3_controller_snap(bapi_camera3_controller_t controller, float x, float y)
{
	if (controller == NULL) return;
	controller->focus_x		= x;
	controller->focus_y		= y;
	controller->initialized = 1;
	controller_apply(controller);
}

int bapi_camera3_controller_update(bapi_camera3_controller_t controller, float delta_time, float x,
								   float y)
{
	if (controller == NULL || !isfinite(x) || !isfinite(y)) return -1;

	if (!controller->initialized) {
		bapi_camera3_controller_snap(controller, x, y);
		return 0;
	}

	float factor = 1.0f;
	if (delta_time > 0.0f) factor = controller->smoothing * delta_time;
	if (factor > 1.0f) factor = 1.0f;
	if (factor < 0.0f) factor = 0.0f;

	controller->focus_x += (x - controller->focus_x) * factor;
	controller->focus_y += (y - controller->focus_y) * factor;
	controller_apply(controller);
	return 0;
}

void bapi_camera3_controller_get(bapi_camera3_controller_t controller, bapi_camera3_t *out_camera)
{
	if (out_camera == NULL) return;
	if (controller == NULL) {
		bapi_camera3_init(out_camera, 0.0f, 0.0f);
		return;
	}
	*out_camera = controller->camera;
}
