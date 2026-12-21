#pragma once

/* Frame timing, manual presentation and deferred drawing share one boundary. */
void bapi_render_new_frame(void);
/* 1 for a present, 0 for a duplicate end, -1 for a discarded transaction. */
int	 bapi_render_finish_frame(void);
void bapi_render_shutdown(void);
void bapi_render_fail(void);

/* A batch must be closed before commit. Its discard callback never draws. */
typedef void (*bapi_render_cleanup_t)(void);
void bapi_render_track_batch(bapi_render_cleanup_t discard);
void bapi_render_close_batch(bapi_render_cleanup_t discard);
void bapi_render_register_25d_cleanup(bapi_render_cleanup_t cleanup);
