/* Modified 2026-12-25: added camera-facing billboard sprite rendering. */

#include "BridgeEngine.h"
#include "internal/bapi_internal.h"
#include "internal/engine/render25d_internal.h"
#include "internal/engine/render_transaction.h"
#include "internal/engine/texture_internal.h"
#include "internal/platform/platform.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* Deferred 2.5D draw list.
 *
 * Immediate 2D drawing has no global ordering, so 2.5D collects world-space
 * quads, sorts them by (layer, depth, insertion order) and emits batched
 * textured geometry. State is module-static: exactly one frame may be open at a
 * time, which matches the single-threaded frame loop this engine ships with.
 */

typedef struct {
	bapi_r25d_item_t item;
	int				 sequence;
	float			 sx[4];
	float			 sy[4];
	int				 visible;
} r25d_entry_t;

static struct {
	int					   frame_open;
	bapi_camera3_t		   camera;
	r25d_entry_t		  *entries;
	int					   count;
	int					   capacity;
	int					   sequence;
	bapi_render25d_stats_t stats;
	plat_vertex_t		  *vertices;
	int					  *indices;
	int					   vertex_capacity;
	plat_texture_t		   white;
	bapi_color_t		   ambient;
	int					   fog_enabled;
	bapi_color_t		   fog_color;
	float				   fog_near;
	float				   fog_far;
} g_r25d;

/* Quads without a sprite (ground tint fills, shadows) still need a texture for
 * the platform geometry call, so they sample a 1x1 white texel. */
static plat_texture_t r25d_white_texture(void)
{
	if (g_r25d.white != NULL) return g_r25d.white;

	const plat_interface_t *plat = plat_get();
	if (!plat || !plat->texture.create_texture || !plat->texture.update_texture) return NULL;

	plat_texture_t texture =
		plat->texture.create_texture(bapi_internal_get_renderer(), PLAT_PIXELFORMAT_ARGB8888,
									 PLAT_TEXTUREACCESS_STREAMING, 1, 1);
	if (texture == NULL) return NULL;

	const uint32_t white = 0xFFFFFFFFu;
	if (plat->texture.update_texture(texture, &white, (int)sizeof(white)) != 0) {
		if (plat->texture.destroy_texture) plat->texture.destroy_texture(texture);
		return NULL;
	}
	g_r25d.white = texture;
	return texture;
}

static void r25d_reset_atmosphere(void)
{
	g_r25d.ambient	   = (bapi_color_t){255, 255, 255, 255};
	g_r25d.fog_enabled = 0;
	g_r25d.fog_color   = (bapi_color_t){255, 255, 255, 255};
	g_r25d.fog_near	   = 0.0f;
	g_r25d.fog_far	   = 0.0f;
}

void bapi_render25d_set_ambient(bapi_color_t color)
{
	g_r25d.ambient = color;
}

void bapi_render25d_set_fog(bapi_color_t color, float near_depth, float far_depth)
{
	if (!(far_depth > near_depth)) return;
	g_r25d.fog_enabled = 1;
	g_r25d.fog_color   = color;
	g_r25d.fog_near	   = near_depth;
	g_r25d.fog_far	   = far_depth;
}

void bapi_render25d_clear_atmosphere(void)
{
	r25d_reset_atmosphere();
}

/* Ambient multiply, then depth fog blend. */
static bapi_color_t r25d_shade(bapi_color_t tint, float depth)
{
	bapi_color_t out;
	out.r = (uint8_t)((int)tint.r * (int)g_r25d.ambient.r / 255);
	out.g = (uint8_t)((int)tint.g * (int)g_r25d.ambient.g / 255);
	out.b = (uint8_t)((int)tint.b * (int)g_r25d.ambient.b / 255);
	out.a = (uint8_t)((int)tint.a * (int)g_r25d.ambient.a / 255);

	if (!g_r25d.fog_enabled) return out;

	float span = g_r25d.fog_far - g_r25d.fog_near;
	float t	   = span > 0.0f ? (depth - g_r25d.fog_near) / span : 0.0f;
	if (t <= 0.0f) return out;
	if (t > 1.0f) t = 1.0f;

	out.r = (uint8_t)((float)out.r + ((float)g_r25d.fog_color.r - (float)out.r) * t);
	out.g = (uint8_t)((float)out.g + ((float)g_r25d.fog_color.g - (float)out.g) * t);
	out.b = (uint8_t)((float)out.b + ((float)g_r25d.fog_color.b - (float)out.b) * t);
	return out;
}

static void r25d_clear_frame(void)
{
	g_r25d.count	= 0;
	g_r25d.sequence = 0;
}

static int r25d_reserve(int needed)
{
	if (needed <= g_r25d.capacity) return 0;

	int			  new_capacity = g_r25d.capacity <= 0 ? 256 : g_r25d.capacity;
	r25d_entry_t *grown;
	while (new_capacity < needed) new_capacity *= 2;

	grown = (r25d_entry_t *)realloc(g_r25d.entries, (size_t)new_capacity * sizeof(*grown));
	if (!grown) {
		bapi_set_last_error("render25d: out of memory for %d quads", new_capacity);
		return -1;
	}
	memset(grown + g_r25d.capacity, 0, (size_t)(new_capacity - g_r25d.capacity) * sizeof(*grown));
	g_r25d.entries	= grown;
	g_r25d.capacity = new_capacity;
	return 0;
}

static int r25d_reserve_emit(int quads)
{
	int needed = quads * 4;
	if (needed <= g_r25d.vertex_capacity) return 0;

	int			   new_capacity = g_r25d.vertex_capacity <= 0 ? 1024 : g_r25d.vertex_capacity;
	plat_vertex_t *vertices;
	int			  *indices;
	while (new_capacity < needed) new_capacity *= 2;

	vertices = (plat_vertex_t *)realloc(g_r25d.vertices, (size_t)new_capacity * sizeof(*vertices));
	if (!vertices) {
		bapi_set_last_error("render25d: out of memory for %d vertices", new_capacity);
		return -1;
	}
	g_r25d.vertices = vertices;

	indices = (int *)realloc(g_r25d.indices, (size_t)new_capacity * 3 * sizeof(*indices) / 2);
	if (!indices) {
		bapi_set_last_error("render25d: out of memory for %d indices", new_capacity);
		return -1;
	}
	g_r25d.indices		   = indices;
	g_r25d.vertex_capacity = new_capacity;
	return 0;
}

static void r25d_shutdown(void)
{
	const plat_interface_t *plat = plat_get();
	if (g_r25d.white && plat && plat->texture.destroy_texture)
		plat->texture.destroy_texture(g_r25d.white);
	free(g_r25d.entries);
	free(g_r25d.vertices);
	free(g_r25d.indices);
	memset(&g_r25d, 0, sizeof(g_r25d));
}

void bapi_render25d_begin(const bapi_camera3_t *camera)
{
	r25d_clear_frame();
	g_r25d.stats = (bapi_render25d_stats_t){0, 0, 0, 0};

	r25d_reset_atmosphere();

	if (!camera) {
		bapi_render_fail();
		g_r25d.frame_open = 0;
		return;
	}
	bapi_render_register_25d_cleanup(r25d_shutdown);
	bapi_render_track_batch(bapi_render25d_reset);
	g_r25d.camera	  = *camera;
	g_r25d.frame_open = 1;
}

int bapi_r25d_push_quad(const bapi_r25d_item_t *item)
{
	if (!item || !g_r25d.frame_open) return -1;
	if (r25d_reserve(g_r25d.count + 1) != 0) {
		bapi_render_fail();
		return -1;
	}

	r25d_entry_t *entry = &g_r25d.entries[g_r25d.count++];
	entry->item			= *item;
	entry->sequence		= g_r25d.sequence++;
	entry->visible		= 0;
	g_r25d.stats.submitted++;
	return 0;
}

const bapi_camera3_t *bapi_r25d_camera(void)
{
	return g_r25d.frame_open ? &g_r25d.camera : NULL;
}

int bapi_r25d_visible(bapi_vec3_t world, float margin)
{
	if (!g_r25d.frame_open) return 1;

	bapi_vec2_t screen = bapi_camera3_world_to_screen(&g_r25d.camera, world);
	if (!isfinite(screen.x) || !isfinite(screen.y)) return 0;

	float width	 = g_r25d.camera.viewport_width;
	float height = g_r25d.camera.viewport_height;
	if (width <= 0.0f || height <= 0.0f) return 1;

	return !(screen.x < -margin || screen.x > width + margin || screen.y < -margin ||
			 screen.y > height + margin);
}

int bapi_render25d_sprite(bapi_texture_t texture, bapi_rect_t source, bapi_vec3_t base, float width,
						  float height, bapi_color_t tint)
{
	if (!g_r25d.frame_open) return -1;

	float half_width = width * 0.5f;
	float top_z		 = base.z + height;

	bapi_r25d_item_t item;
	memset(&item, 0, sizeof(item));
	item.texture = texture;
	item.source	 = source;
	item.tint	 = tint;
	item.layer	 = BAPI_R25D_LAYER_OBJECT;
	/* Baseline depth: what the sprite stands on decides its sort position. */
	item.depth		= base.y;
	item.corners[0] = (bapi_vec3_t){base.x - half_width, base.y, top_z};
	item.corners[1] = (bapi_vec3_t){base.x + half_width, base.y, top_z};
	item.corners[2] = (bapi_vec3_t){base.x + half_width, base.y, base.z};
	item.corners[3] = (bapi_vec3_t){base.x - half_width, base.y, base.z};
	return bapi_r25d_push_quad(&item);
}

int bapi_render25d_billboard_sprite(bapi_texture_t texture, bapi_rect_t source, bapi_vec3_t base,
									float width, float height, bapi_color_t tint)
{
	if (!g_r25d.frame_open) return -1;

	float		half_width = width * 0.5f;
	float		right_x	   = cosf(g_r25d.camera.yaw);
	float		right_y	   = sinf(g_r25d.camera.yaw);
	bapi_vec3_t left	   = {base.x - right_x * half_width, base.y - right_y * half_width, base.z};
	bapi_vec3_t right	   = {base.x + right_x * half_width, base.y + right_y * half_width, base.z};

	bapi_r25d_item_t item;
	memset(&item, 0, sizeof(item));
	item.texture	= texture;
	item.source		= source;
	item.tint		= tint;
	item.layer		= BAPI_R25D_LAYER_OBJECT;
	item.depth		= base.y;
	item.corners[0] = (bapi_vec3_t){left.x, left.y, base.z + height};
	item.corners[1] = (bapi_vec3_t){right.x, right.y, base.z + height};
	item.corners[2] = right;
	item.corners[3] = left;
	return bapi_r25d_push_quad(&item);
}

int bapi_render25d_shadow(bapi_vec3_t base, float radius, bapi_color_t color)
{
	if (!g_r25d.frame_open) return -1;
	if (radius <= 0.0f) return -1;

	bapi_r25d_item_t item;
	memset(&item, 0, sizeof(item));
	item.texture = NULL;
	item.tint	 = color;
	item.layer	 = BAPI_R25D_LAYER_GROUND;
	/* Same baseline as its sprite; the ground layer draws it first. */
	item.depth		= base.y;
	item.corners[0] = (bapi_vec3_t){base.x - radius, base.y - radius, base.z};
	item.corners[1] = (bapi_vec3_t){base.x + radius, base.y - radius, base.z};
	item.corners[2] = (bapi_vec3_t){base.x + radius, base.y + radius, base.z};
	item.corners[3] = (bapi_vec3_t){base.x - radius, base.y + radius, base.z};
	return bapi_r25d_push_quad(&item);
}

int bapi_render25d_ground_rect(bapi_rect_t rect, float z, bapi_color_t tint)
{
	if (!g_r25d.frame_open) return -1;
	if (!(rect.w > 0.0f) || !(rect.h > 0.0f)) return -1;

	bapi_r25d_item_t item;
	memset(&item, 0, sizeof(item));
	item.texture = NULL;
	item.tint	 = tint;
	item.layer	 = BAPI_R25D_LAYER_GROUND;
	/* Floors are the backdrop: the largest depth is drawn first. */
	item.depth		= 1.0e9f;
	item.corners[0] = (bapi_vec3_t){rect.x, rect.y, z};
	item.corners[1] = (bapi_vec3_t){rect.x + rect.w, rect.y, z};
	item.corners[2] = (bapi_vec3_t){rect.x + rect.w, rect.y + rect.h, z};
	item.corners[3] = (bapi_vec3_t){rect.x, rect.y + rect.h, z};
	return bapi_r25d_push_quad(&item);
}

static int r25d_compare(const void *left, const void *right)
{
	const r25d_entry_t *a = (const r25d_entry_t *)left;
	const r25d_entry_t *b = (const r25d_entry_t *)right;

	/* Painter's algorithm: larger depth is farther, so it must be drawn first.
	 * The layer only breaks ties at equal depth, which keeps a floor quad under the
	 * walls standing on it and a shadow under its own sprite. */
	if (a->item.depth != b->item.depth) return a->item.depth > b->item.depth ? -1 : 1;
	if (a->item.layer != b->item.layer) return a->item.layer < b->item.layer ? -1 : 1;
	if (a->sequence != b->sequence) return a->sequence < b->sequence ? -1 : 1;
	return 0;
}

static void r25d_project(int index)
{
	r25d_entry_t *entry = &g_r25d.entries[index];
	float		  min_x = 0.0f, max_x = 0.0f, min_y = 0.0f, max_y = 0.0f;

	for (int corner = 0; corner < 4; corner++) {
		bapi_vec2_t screen =
			bapi_camera3_world_to_screen(&g_r25d.camera, entry->item.corners[corner]);
		if (!isfinite(screen.x) || !isfinite(screen.y)) {
			entry->visible = 0;
			return;
		}
		entry->sx[corner] = screen.x;
		entry->sy[corner] = screen.y;
		if (corner == 0) {
			min_x = max_x = screen.x;
			min_y = max_y = screen.y;
			continue;
		}
		if (screen.x < min_x) min_x = screen.x;
		if (screen.x > max_x) max_x = screen.x;
		if (screen.y < min_y) min_y = screen.y;
		if (screen.y > max_y) max_y = screen.y;
	}

	float viewport_width  = g_r25d.camera.viewport_width;
	float viewport_height = g_r25d.camera.viewport_height;
	if (viewport_width <= 0.0f || viewport_height <= 0.0f) {
		entry->visible = 1;
		return;
	}
	entry->visible =
		!(max_x < 0.0f || min_x > viewport_width || max_y < 0.0f || min_y > viewport_height);
}

static void r25d_emit_run(const r25d_entry_t *run, int run_count)
{
	if (run_count <= 0) return;
	const plat_interface_t *plat = plat_get();
	if (!plat || !plat->renderer.render_geometry_textured) {
		bapi_render_fail();
		return;
	}

	bapi_texture_t texture			= run[0].item.texture;
	int			   tex_w			= 1;
	int			   tex_h			= 1;
	plat_texture_t platform_texture = NULL;
	if (texture) {
		bapi_texture_get_size(texture, &tex_w, &tex_h);
		platform_texture = texture->platform_texture;
	} else {
		/* Untextured quad: sample a 1x1 white texel so tint drives the colour. */
		platform_texture = r25d_white_texture();
	}
	if (platform_texture == NULL) {
		bapi_render_fail();
		return;
	}
	if (tex_w <= 0) tex_w = 1;
	if (tex_h <= 0) tex_h = 1;

	for (int i = 0; i < run_count; i++) {
		const r25d_entry_t *entry = &run[i];
		const float			u0	  = entry->item.source.x / (float)tex_w;
		const float			v0	  = entry->item.source.y / (float)tex_h;
		const float			u1	  = (entry->item.source.x + entry->item.source.w) / (float)tex_w;
		const float			v1	  = (entry->item.source.y + entry->item.source.h) / (float)tex_h;

		bapi_color_t   tint	  = r25d_shade(entry->item.tint, entry->item.depth);
		plat_vertex_t *vertex = &g_r25d.vertices[i * 4];
		int			  *index  = &g_r25d.indices[i * 6];
		int			   base	  = i * 4;

		vertex[0] =
			(plat_vertex_t){entry->sx[0], entry->sy[0], u0, v0, tint.r, tint.g, tint.b, tint.a};
		vertex[1] =
			(plat_vertex_t){entry->sx[1], entry->sy[1], u1, v0, tint.r, tint.g, tint.b, tint.a};
		vertex[2] =
			(plat_vertex_t){entry->sx[2], entry->sy[2], u1, v1, tint.r, tint.g, tint.b, tint.a};
		vertex[3] =
			(plat_vertex_t){entry->sx[3], entry->sy[3], u0, v1, tint.r, tint.g, tint.b, tint.a};

		index[0] = base + 0;
		index[1] = base + 1;
		index[2] = base + 2;
		index[3] = base + 0;
		index[4] = base + 2;
		index[5] = base + 3;
	}

	plat->renderer.render_geometry_textured(bapi_internal_get_renderer(), platform_texture,
											g_r25d.vertices, run_count * 4, g_r25d.indices,
											run_count * 6);
}

void bapi_render25d_end(void)
{
	if (!g_r25d.frame_open) return;

	/* Compact in place before sorting. No per-frame array of pointers is needed. */
	int emitted = 0;
	for (int i = 0; i < g_r25d.count; i++) {
		r25d_project(i);
		if (!g_r25d.entries[i].visible) continue;
		if (emitted != i) g_r25d.entries[emitted] = g_r25d.entries[i];
		emitted++;
	}
	g_r25d.stats.emitted = emitted;
	if (emitted > 1) qsort(g_r25d.entries, (size_t)emitted, sizeof(r25d_entry_t), r25d_compare);

	if (r25d_reserve_emit(emitted) != 0) {
		bapi_render_fail();
	} else {
		for (int first = 0; first < emitted;) {
			int end = first + 1;
			while (end < emitted &&
				   g_r25d.entries[end].item.texture == g_r25d.entries[first].item.texture)
				end++;
			r25d_emit_run(&g_r25d.entries[first], end - first);
			g_r25d.stats.draw_calls++;
			if (first > 0) g_r25d.stats.texture_switches++;
			first = end;
		}
	}
	bapi_render25d_reset();
}

void bapi_render25d_get_stats(bapi_render25d_stats_t *out_stats)
{
	if (out_stats) *out_stats = g_r25d.stats;
}

void bapi_render25d_reset(void)
{
	bapi_render_close_batch(bapi_render25d_reset);
	r25d_clear_frame();
	g_r25d.frame_open = 0;
}
