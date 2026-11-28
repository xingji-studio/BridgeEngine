#include "BridgeEngine.h"
#include "internal/bapi_internal.h"

#include <math.h>

/* Orthographic 2.5D camera.
 *
 * Gameplay stays on the (x, y) ground plane; z is world height. The camera is
 * described by an orthonormal basis instead of a matrix stack so projection and
 * inverse projection stay symmetrical:
 *
 *   right   = ( cos(yaw),              sin(yaw),              0          )
 *   up      = (-sin(yaw)*sin(pitch),   cos(yaw)*sin(pitch),   cos(pitch) )
 *   forward = up x right
 *           = (-sin(yaw)*cos(pitch),  cos(yaw)*cos(pitch),  -sin(pitch) )
 *
 *   d        = world - target
 *   screen_x = w/2 + dot(d, right) * zoom
 *   screen_y = h/2 - dot(d, up)    * zoom
 *   depth    = dot(d, forward)              (larger = farther away)
 */

#define CAMERA3_PITCH_MIN 0.001f
#define CAMERA3_PITCH_MAX 1.5533f

static float camera3_half_extent(float value)
{
	return (value > 0.0f ? value : 1.0f) * 0.5f;
}

static bapi_vec3_t camera3_right(const bapi_camera3_t *camera)
{
	return (bapi_vec3_t){cosf(camera->yaw), sinf(camera->yaw), 0.0f};
}

static bapi_vec3_t camera3_up(const bapi_camera3_t *camera)
{
	float sin_yaw	= sinf(camera->yaw);
	float cos_yaw	= cosf(camera->yaw);
	float sin_pitch = sinf(camera->pitch);
	float cos_pitch = cosf(camera->pitch);
	return (bapi_vec3_t){-sin_yaw * sin_pitch, cos_yaw * sin_pitch, cos_pitch};
}

static bapi_vec3_t camera3_forward(const bapi_camera3_t *camera)
{
	float sin_yaw	= sinf(camera->yaw);
	float cos_yaw	= cosf(camera->yaw);
	float cos_pitch = cosf(camera->pitch);
	return (bapi_vec3_t){-sin_yaw * cos_pitch, cos_yaw * cos_pitch, -sinf(camera->pitch)};
}

static float vec3_dot(bapi_vec3_t a, bapi_vec3_t b)
{
	return a.x * b.x + a.y * b.y + a.z * b.z;
}

static bapi_vec3_t vec3_sub(bapi_vec3_t a, bapi_vec3_t b)
{
	return (bapi_vec3_t){a.x - b.x, a.y - b.y, a.z - b.z};
}

static bapi_vec3_t vec3_scale(bapi_vec3_t v, float scale)
{
	return (bapi_vec3_t){v.x * scale, v.y * scale, v.z * scale};
}

static bapi_vec3_t vec3_add(bapi_vec3_t a, bapi_vec3_t b)
{
	return (bapi_vec3_t){a.x + b.x, a.y + b.y, a.z + b.z};
}

void bapi_camera3_init(bapi_camera3_t *camera, float viewport_width, float viewport_height)
{
	if (!camera) return;
	camera->target = (bapi_vec3_t){0.0f, 0.0f, 0.0f};
	camera->yaw	   = BAPI_CAMERA3_DEFAULT_YAW;
	camera->pitch  = BAPI_CAMERA3_DEFAULT_PITCH;
	if (camera->pitch < CAMERA3_PITCH_MIN) camera->pitch = CAMERA3_PITCH_MIN;
	if (camera->pitch > CAMERA3_PITCH_MAX) camera->pitch = CAMERA3_PITCH_MAX;
	camera->zoom			= 1.0f;
	camera->viewport_width	= viewport_width;
	camera->viewport_height = viewport_height;
	camera->near_z			= -4096.0f;
	camera->far_z			= 4096.0f;
}

bapi_vec3_t bapi_camera3_world_to_view(const bapi_camera3_t *camera, bapi_vec3_t world)
{
	if (!camera) return world;
	bapi_vec3_t d = vec3_sub(world, camera->target);
	return (bapi_vec3_t){vec3_dot(d, camera3_right(camera)), vec3_dot(d, camera3_up(camera)),
						 vec3_dot(d, camera3_forward(camera))};
}

bapi_vec2_t bapi_camera3_world_to_screen(const bapi_camera3_t *camera, bapi_vec3_t world)
{
	if (!camera) return (bapi_vec2_t){0.0f, 0.0f};
	bapi_vec3_t view = bapi_camera3_world_to_view(camera, world);
	return (bapi_vec2_t){camera3_half_extent(camera->viewport_width) + view.x * camera->zoom,
						 camera3_half_extent(camera->viewport_height) - view.y * camera->zoom};
}

float bapi_camera3_depth_of(const bapi_camera3_t *camera, bapi_vec3_t world)
{
	if (!camera) return 0.0f;
	bapi_vec3_t d = vec3_sub(world, camera->target);
	return vec3_dot(d, camera3_forward(camera));
}

void bapi_camera3_screen_to_ray(const bapi_camera3_t *camera, float screen_x, float screen_y,
								bapi_vec3_t *out_origin, bapi_vec3_t *out_direction)
{
	if (!camera) {
		if (out_origin) *out_origin = (bapi_vec3_t){0.0f, 0.0f, 0.0f};
		if (out_direction) *out_direction = (bapi_vec3_t){0.0f, 0.0f, -1.0f};
		return;
	}

	float zoom = camera->zoom != 0.0f ? camera->zoom : 1.0f;
	/* Pixel offsets from the viewport centre, converted back to world units. */
	float px = (screen_x - camera3_half_extent(camera->viewport_width)) / zoom;
	float py = (camera3_half_extent(camera->viewport_height) - screen_y) / zoom;

	/* Orthographic: every screen point maps to a parallel ray. The origin is the
	 * point with depth 0, i.e. target + px*right + py*up, which satisfies both
	 * basis constraints by construction. The direction is -forward. */
	bapi_vec3_t origin	  = vec3_add(camera->target, vec3_add(vec3_scale(camera3_right(camera), px),
															  vec3_scale(camera3_up(camera), py)));
	bapi_vec3_t direction = vec3_scale(camera3_forward(camera), -1.0f);

	if (out_origin) *out_origin = origin;
	if (out_direction) *out_direction = direction;
}

int bapi_camera3_screen_to_ground(const bapi_camera3_t *camera, float screen_x, float screen_y,
								  bapi_vec2_t *out_ground)
{
	if (!camera || !out_ground) {
		bapi_set_last_error("camera3_screen_to_ground: null argument");
		return -1;
	}
	if (fabsf(sinf(camera->pitch)) < 0.001f) {
		bapi_set_last_error("camera3_screen_to_ground: pitch %.4f is degenerate", camera->pitch);
		return -1;
	}

	bapi_vec3_t origin;
	bapi_vec3_t direction;
	bapi_camera3_screen_to_ray(camera, screen_x, screen_y, &origin, &direction);

	/* origin.z + s * direction.z == 0; direction.z is sin(pitch), always > 0 for a
	 * camera looking down, so the division is safe under the guard above. */
	float s = -origin.z / direction.z;
	float x = origin.x + direction.x * s;
	float y = origin.y + direction.y * s;

	if (!isfinite(x) || !isfinite(y)) {
		bapi_set_last_error("camera3_screen_to_ground: non-finite result");
		return -1;
	}
	*out_ground = (bapi_vec2_t){x, y};
	return 0;
}
