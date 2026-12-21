#include "BridgeEngine.h"
#include "internal/bapi_internal.h"
#include "internal/platform/sdl3_internal.h"
#include <stdio.h>
#include <string.h>

void bapi_video_cleanup(void) {}
void bapi_audio_cleanup(void) {}
void bapi_log_shutdown(void) {}

static void SDLCALL log_message(void *userdata, int category, SDL_LogPriority priority,
								const char *message)
{
	(void)userdata;
	(void)category;
	(void)priority;
	fprintf(stderr, "%s\n", message);
}

#define CHECK(expr)                                                                                \
	do {                                                                                           \
		if (!(expr)) {                                                                             \
			fprintf(stderr, "line %d: %s (%s, SDL %s)\n", __LINE__, #expr, bapi_get_last_error(),  \
					SDL_GetError());                                                               \
			bapi_engine_quit();                                                                    \
			return 1;                                                                              \
		}                                                                                          \
	} while (0)

static int gpu_pixel_matches(struct sdlgpu_context *gpu, int x, int y, bapi_color_t expected)
{
	SDL_GPUDevice		*device;
	SDL_GPUTextureFormat format;
	SDL_GPUTexture		*front = sdlgpu_test_front(gpu, &device, &format);
	if (!front) return 0;
	SDL_GPUTransferBufferCreateInfo info   = {SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, 4, 0};
	SDL_GPUTransferBuffer		   *buffer = SDL_CreateGPUTransferBuffer(device, &info);
	if (!buffer) return 0;
	SDL_GPUCommandBuffer *cmd  = SDL_AcquireGPUCommandBuffer(device);
	SDL_GPUCopyPass		 *copy = cmd ? SDL_BeginGPUCopyPass(cmd) : NULL;
	int					  ok   = 0;
	if (copy) {
		SDL_GPUTextureRegion	   src = {front, 0, 0, (Uint32)x, (Uint32)y, 0, 1, 1, 1};
		SDL_GPUTextureTransferInfo dst = {buffer, 0, 0, 0};
		SDL_DownloadFromGPUTexture(copy, &src, &dst);
		SDL_EndGPUCopyPass(copy);
		if (SDL_SubmitGPUCommandBuffer(cmd) && SDL_WaitForGPUIdle(device)) {
			const Uint8 *p = SDL_MapGPUTransferBuffer(device, buffer, false);
			if (p) {
				int bgra = format == SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM;
				ok		 = p[bgra ? 2 : 0] == expected.r && p[1] == expected.g &&
					 p[bgra ? 0 : 2] == expected.b;
				SDL_UnmapGPUTransferBuffer(device, buffer);
			}
		}
	} else if (cmd) {
		SDL_CancelGPUCommandBuffer(cmd);
	}
	SDL_ReleaseGPUTransferBuffer(device, buffer);
	return ok;
}

/* Read the actual retained image. Window backbuffer contents are undefined after present. */
static int pixel_matches(plat_renderer_t renderer, int x, int y, bapi_color_t expected)
{
	if (renderer->gpu) return gpu_pixel_matches(renderer->gpu, x, y, expected);
	SDL_Renderer *sdl	= renderer->renderer;
	SDL_Texture	 *saved = SDL_GetRenderTarget(sdl);
	if (!renderer->front || !SDL_SetRenderTarget(sdl, renderer->front)) return 0;
	SDL_Rect	 rect  = {x, y, 1, 1};
	SDL_Surface *pixel = SDL_RenderReadPixels(sdl, &rect);
	Uint8		 r, g, b, a;
	int ok = pixel && SDL_ReadSurfacePixel(pixel, 0, 0, &r, &g, &b, &a) && r == expected.r &&
			 g == expected.g && b == expected.b;
	if (pixel) SDL_DestroySurface(pixel);
	return SDL_SetRenderTarget(sdl, saved) && ok;
}

int main(int argc, char **argv)
{
	/* CTest uses the headless software driver. --vulkan exercises the same
	 * transaction boundaries on machines with a window system and a GPU. */
	int vulkan = argc > 1 && strcmp(argv[1], "--vulkan") == 0;
	SDL_SetLogOutputFunction(log_message, NULL);
	bapi_renderer_backend_t backend = vulkan ? BAPI_RENDERER_VULKAN : BAPI_RENDERER_SDL;
	bapi_color_t			red		= bapi_color(210, 0, 0, 255);
	bapi_color_t			green	= bapi_color(0, 200, 0, 255);
	bapi_color_t			blue	= bapi_color(0, 0, 240, 255);
	bapi_camera3_t			camera;
	bapi_camera3_init(&camera, 128, 96);

	CHECK(bapi_render_transaction_begin() != 0);
	for (int cycle = 0; cycle < 2; cycle++) {
		CHECK(bapi_engine_init_ex("BridgeEngine transaction test", 128, 96, backend) == 0);
		bapi_text_init();
		plat_renderer_t renderer = bapi_internal_get_renderer();
		CHECK(bapi_engine_get_renderer_backend() == backend);
		CHECK(bapi_render_transaction_commit() != 0);
		CHECK(bapi_render_transaction_begin() == 0);
		bapi_fill_rect(0, 0, 128, 96, red);
		CHECK(bapi_render_transaction_commit() == 0);
		bapi_render_present();
		SDL_Texture *first = renderer->front;
		CHECK(pixel_matches(renderer, 64, 48, red));

		bapi_frame_begin();
		CHECK(bapi_render_transaction_begin() == 0);
		CHECK(bapi_render_transaction_begin() != 0);
		bapi_render25d_begin(&camera);
		CHECK(bapi_render25d_ground_rect((bapi_rect_t){-500, -500, 1000, 1000}, 0, green) == 0);
		bapi_render25d_end();
		bapi_render_present();
		bapi_delay(100);
		CHECK(pixel_matches(renderer, 64, 48, red));
		bapi_render_clear();
		bapi_fill_rect(2, 2, 10, 10, blue);
		for (int i = 0; i < 72; i++) {
			char line[32];
			snprintf(line, sizeof(line), "HUD %d", i);
			bapi_draw_text(line, 20, 65, 12, red);
		}
		CHECK(bapi_render_transaction_commit() == 0);
		CHECK(bapi_render_transaction_commit() != 0);
		CHECK(pixel_matches(renderer, 64, 48, red));
		bapi_frame_end();
		bapi_frame_end();
		if (!vulkan) CHECK(renderer->front != first && renderer->back == first);
		CHECK(pixel_matches(renderer, 64, 48, green));
		CHECK(pixel_matches(renderer, 5, 5, blue));

		for (int step = 0; step < 6; step++) {
			bapi_frame_begin();
			CHECK(bapi_render_transaction_begin() == 0);
			bapi_fill_rect(0, 0, 128, 96, red);
			if (step == 0) bapi_render_transaction_abort();
			if (step == 1) {
				CHECK(bapi_render_transaction_commit() == 0);
				bapi_render_transaction_abort();
			}
			if (step == 2) {
				bapi_render25d_begin(&camera);
				CHECK(bapi_render_transaction_commit() != 0);
			}
			if (step == 3) {
				bapi_sprite_batch_begin();
				CHECK(bapi_render_transaction_commit() != 0);
			}
			if (step == 4) {
				bapi_render25d_begin(NULL);
				CHECK(bapi_render_transaction_commit() != 0);
			}
			/* Step 5 deliberately ends a frame without a commit. */
			bapi_frame_end();
			CHECK(pixel_matches(renderer, 64, 48, green));
		}

		bapi_render_clear();
		CHECK(bapi_render_transaction_begin() == 0);
		bapi_fill_rect(0, 0, 128, 96, blue);
		CHECK(bapi_render_transaction_commit() == 0);
		bapi_render_present();
		if (!vulkan) CHECK(renderer->front == first);
		CHECK(pixel_matches(renderer, 64, 48, blue));

		/* Reject a partial image if the renderer cannot finish recording. */
		CHECK(bapi_render_transaction_begin() == 0);
		if (vulkan) {
			/* More than SDLGPU_MAX_VERTICES in one frame. */
			for (int i = 0; i < 44000; i++) bapi_fill_rect(0, 0, 2, 2, red);
		} else {
			renderer->draw_failed = true;
		}
		CHECK(bapi_render_transaction_commit() != 0);
		bapi_render_present();
		CHECK(pixel_matches(renderer, 64, 48, blue));

		SDL_Window *window = bapi_internal_get_native_window();
		CHECK(SDL_SetWindowSize(window, 160, 112));
		SDL_SyncWindow(window);
		CHECK(bapi_render_transaction_begin() == 0);
		bapi_fill_rect(0, 0, 160, 112, red);
		CHECK(bapi_render_transaction_commit() == 0);
		bapi_render_present();
		if (!vulkan) CHECK(renderer->front->w == 160 && renderer->front->h == 112);
		CHECK(pixel_matches(renderer, 150, 105, red));
		bapi_set_logical_size(80, 56);
		CHECK(bapi_render_transaction_begin() == 0);
		bapi_fill_rect(0, 0, 80, 56, green);
		CHECK(bapi_render_transaction_commit() == 0);
		bapi_render_present();
		if (!vulkan) CHECK(renderer->front->w == 80 && renderer->front->h == 56);
		CHECK(pixel_matches(renderer, 70, 52, green));
		CHECK(bapi_render_transaction_begin() == 0);
		bapi_engine_quit();
	}
	return 0;
}
