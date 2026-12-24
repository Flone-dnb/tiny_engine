#pragma once

#include <stdbool.h>

/* FPS stats and some buttons in the editor's viewport (widgets in game's world) */
typedef struct te_viewport_overlay te_viewport_overlay;
struct te_world;

te_viewport_overlay* viewport_overlay_create(struct te_world* game_world);

/* must be destroyed before the game world is destroyed */
void viewport_overlay_destroy(te_viewport_overlay* vo);

void viewport_overlay_set_visibility(te_viewport_overlay* vo, bool is_visible);

void viewport_overlay_tick(te_viewport_overlay* vo, float delta_time_sec);
