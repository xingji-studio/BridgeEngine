#include "internal/engine/render_transaction.h"
#include "BridgeEngine.h"
#include "internal/bapi_internal.h"
#include "internal/platform/platform.h"

typedef enum {
	RENDER_IDLE,
	RENDER_RECORDING,
	RENDER_READY,
	RENDER_DROPPED,
	RENDER_DONE
} render_phase_t;

static render_phase_t		 g_phase;
static int					 g_failed;
static bapi_render_cleanup_t g_discard_batch;
static bapi_render_cleanup_t g_cleanup_25d;

void bapi_render_register_25d_cleanup(bapi_render_cleanup_t cleanup)
{
	g_cleanup_25d = cleanup;
}

void bapi_render_track_batch(bapi_render_cleanup_t discard)
{
	if (g_phase != RENDER_RECORDING) return;
	if (g_discard_batch) {
		g_failed = 1;
		g_discard_batch();
	}
	g_discard_batch = discard;
}

void bapi_render_close_batch(bapi_render_cleanup_t discard)
{
	if (g_discard_batch == discard) g_discard_batch = NULL;
}

void bapi_render_fail(void)
{
	if (g_phase == RENDER_RECORDING) g_failed = 1;
}

void bapi_render_clear(void)
{
	const plat_interface_t *plat	 = plat_get();
	plat_renderer_t			renderer = bapi_internal_get_renderer();
	if (!plat || !renderer || g_phase == RENDER_RECORDING || g_phase == RENDER_READY) return;
	/* A manual loop starts its next frame here, without a timing helper. */
	g_phase = RENDER_IDLE;
	plat->renderer.set_render_draw_color(renderer, 0, 0, 0, 255);
	plat->renderer.render_clear(renderer);
}

int bapi_render_transaction_begin(void)
{
	const plat_interface_t *plat	 = plat_get();
	plat_renderer_t			renderer = bapi_internal_get_renderer();
	if (g_phase == RENDER_RECORDING || g_phase == RENDER_READY) {
		bapi_set_last_error("render transaction already open or awaiting presentation");
		return -1;
	}

	/* A failed begin must not let frame_end present an empty window buffer. */
	g_phase = RENDER_DROPPED;
	if (!renderer || !plat || !plat->renderer.transaction_begin ||
		!plat->renderer.transaction_commit || !plat->renderer.transaction_abort) {
		bapi_set_last_error("render transactions unavailable on this renderer");
		return -1;
	}
	if (plat->renderer.transaction_begin(renderer) != 0) {
		bapi_set_last_error("failed to begin offscreen rendering");
		return -1;
	}
	g_phase	 = RENDER_RECORDING;
	g_failed = 0;
	/* Initialise once, even if a layer issues a redundant clear later. */
	plat->renderer.set_render_draw_color(renderer, 0, 0, 0, 255);
	plat->renderer.render_clear(renderer);
	return 0;
}

void bapi_render_transaction_abort(void)
{
	if (g_phase != RENDER_RECORDING && g_phase != RENDER_READY) return;
	if (g_discard_batch) g_discard_batch();
	g_discard_batch = NULL;
	plat_get()->renderer.transaction_abort(bapi_internal_get_renderer());
	g_phase = RENDER_DROPPED;
}

int bapi_render_transaction_commit(void)
{
	if (g_phase != RENDER_RECORDING) {
		bapi_set_last_error("no render transaction in progress");
		return -1;
	}
	if (g_discard_batch || g_failed ||
		plat_get()->renderer.transaction_commit(bapi_internal_get_renderer()) != 0) {
		bapi_set_last_error(g_discard_batch ? "unfinished draw batch"
											: "offscreen rendering failed");
		bapi_render_transaction_abort();
		return -1;
	}
	g_phase = RENDER_READY;
	return 0;
}

void bapi_render_present(void)
{
	const plat_interface_t *plat	 = plat_get();
	plat_renderer_t			renderer = bapi_internal_get_renderer();
	if (!plat || !renderer || (g_phase != RENDER_IDLE && g_phase != RENDER_READY)) return;
	g_phase = RENDER_DONE;
	plat->renderer.render_present(renderer);
}

void bapi_render_new_frame(void)
{
	bapi_render_transaction_abort();
	g_phase = RENDER_IDLE;
}

int bapi_render_finish_frame(void)
{
	if (g_phase == RENDER_DONE) return 0;
	if (g_phase == RENDER_RECORDING) bapi_render_transaction_abort();
	if (g_phase == RENDER_DROPPED) {
		g_phase = RENDER_DONE;
		return -1;
	}
	bapi_render_present();
	return 1;
}

void bapi_render_shutdown(void)
{
	bapi_render_new_frame();
	if (g_cleanup_25d) g_cleanup_25d();
	g_cleanup_25d = NULL;
}
