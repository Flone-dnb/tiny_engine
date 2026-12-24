#pragma once

#include <math/vec3.h>

/* binary space partitioning of some area (world), used for collision, physics and ray casts */
typedef struct te_bsp te_bsp;

struct te_collision;

/* note: you don't need to remove collision if the world is being destroyed (BSP will be destroyed in this case) */
void bsp_add_collision(te_bsp* bsp, struct te_collision* collision);
void bsp_remove_collision(te_bsp* bsp, struct te_collision* collision);

unsigned int bsp_get_collision_count(te_bsp* bsp);

/* regenerates the BSP if outdated, BSP must be manually regenerated (no automatic generation) */
void bsp_regenerate(te_bsp* bsp);

/* returns NULL if nothing hit,
 * otherwise returns a valid pointer, a valid out hit normal and changes @ref to arg to the hit pos
 * if @ref from and @ref to are both inside collision @ref to will be changed to be outside collision (with valid hit normal) */
struct te_collision* bsp_cast_ray(te_bsp* bsp, te_vec3 from, te_vec3 to, te_vec3 out_hit_normal);

/* returns the total node count of the BSP, return 0 if the BSP was not generated or empty */
unsigned int bsp_get_node_count(te_bsp* bsp);

#if defined(ENGINE_DEBUG_TOOLS)
/* returns 0 if the BSP was not generated or empty, otherwise returns
 * the maximum depth of the BSP (including 1 for the root node) */
unsigned int bsp_get_max_depth(te_bsp* bsp);
#endif

/* ------------------------------------------------------------------------------------------------
 *                                      PRIVATE API
 * ------------------------------------------------------------------------------------------------ */

/* generally only worlds create BSPs internally */
te_bsp* bsp_create(void);
void bsp_destroy(te_bsp* bsp);
