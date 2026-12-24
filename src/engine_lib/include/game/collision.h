#pragma once

#include <stdbool.h>
#include <math/vec3.h>

/* static (in game, not in the editor) collision */
typedef struct te_collision te_collision;

struct te_game_object_info;
struct te_world;

te_collision* collision_create(void);
void collision_destroy(te_collision* collision);

/* returns always valid pointer */
struct te_game_object_info* collision_get_game_object_info(void);

/* sets position of the collision */
void collision_set_position(te_collision* collision, te_vec3 position);
void collision_get_position(te_collision* collision, te_vec3 out);

/* sets rotation (in degrees) of the collision */
void collision_set_rotation(te_collision* collision, te_vec3 rotation);
void collision_get_rotation(te_collision* collision, te_vec3 out);

/* sets scale of the collision */
void collision_set_scale(te_collision* collision, te_vec3 scale);
void collision_get_scale(te_collision* collision, te_vec3 out);

/* returns NULL if the collision is not spawned in a world */
struct te_world* collision_get_world(te_collision* collision);

/* optionally you can set a name of the collision, the string will be copied
 * returns NULL if was not set previously */
void collision_set_name(te_collision* collision, const char* name);
const char* collision_get_name(te_collision* collision);

/* allows disabling serialization of the collision (enabled by default) */
void collision_set_is_serialization_allowed(te_collision* collision, bool enable);
bool collision_is_serialization_allowed(te_collision* collision);

/* returns unique ID of this type in the type database */
const char* collision_get_type_id(void);
/* registers the type in the type database */
void collision_register_type(void);
