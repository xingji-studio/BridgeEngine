#pragma once

#include "BridgeEngine.h"

/* Sharing point between render25d.c (draw list owner) and tilemap25d.c.
 * Layers keep ground geometry behind object geometry no matter what depth key
 * an individual quad carries. */
#define BAPI_R25D_LAYER_GROUND 0
#define BAPI_R25D_LAYER_OBJECT 1

typedef struct {
	bapi_texture_t texture;
	bapi_rect_t	   source;
	bapi_vec3_t	   corners[4]; /* 0=TL 1=TR 2=BR 3=BL in world space */
	bapi_color_t   tint;
	int			   layer;
	/* Sort key inside a layer; larger draws later (closer to the camera). */
	float depth;
} bapi_r25d_item_t;

/* Queues one projected quad. Returns 0 on success, -1 when no frame is open. */
int bapi_r25d_push_quad(const bapi_r25d_item_t *item);
