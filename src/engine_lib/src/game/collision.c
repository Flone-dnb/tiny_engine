#include <game/collision.h>

#include <stdlib.h>
#include <string.h>
#include <game/game_object_info.h>
#include <world.h>
#include <type_database.h>
#include <io/log.h>
#include <bsp.h>
#if defined(ENGINE_EDITOR)
#include <game/model.h>
#endif

struct te_collision {
    /* NULL if despawned, do not free/destroy this pointer */
    te_world* world;

    /* NULL if not set */
    char* name;

    te_vec3 position;
    te_vec3 rotation; /* in degrees */
    te_vec3 scale;

#if defined(ENGINE_EDITOR)
    /* model to visualize the collision in the editor */
    te_model* editor_model;
#endif

    bool is_serialization_allowed;
};

te_collision*
collision_create(void) {
    te_collision* collision = malloc(sizeof(te_collision));

    collision->world = NULL;
    collision->name = NULL;

    vec3_zero(collision->position);
    vec3_zero(collision->rotation);
    vec3_set(1.0f, 1.0f, 1.0f, collision->scale);

    collision->is_serialization_allowed = true;

#if defined(ENGINE_EDITOR)
    collision->editor_model = NULL;
#endif

    return collision;
}

void
collision_destroy(te_collision* collision) {
    free(collision->name);

    free(collision);
}

static void
add_collision_to_bsp(te_collision* collision) {
    te_bsp* bsp = world_get_bsp(collision->world);
    bsp_add_collision(bsp, collision);
}

static void
remove_collision_from_bsp(te_collision* collision) {
    te_bsp* bsp = world_get_bsp(collision->world);
    bsp_remove_collision(bsp, collision);
}

static void
update_collision_transform_in_bsp(te_collision* collision) {
#if defined(ENGINE_EDITOR)
    remove_collision_from_bsp(collision);
    add_collision_to_bsp(collision);
#else
#if defined(DEBUG)
    log_error(
        __FILE__, __LINE__,
        "changing collision's transform is only allowed in the editor, in other cases "
        "after spawning the collision must be static");
#endif
#endif
}

void
collision_set_position(te_collision* collision, te_vec3 position) {
    vec3_copy(position, collision->position);

#if defined(ENGINE_EDITOR)
    if (collision->editor_model != NULL) {
        model_set_position(collision->editor_model, position);
    }
#endif

    if (collision->world != NULL) {
        update_collision_transform_in_bsp(collision);
    }
}

void
collision_set_rotation(te_collision* collision, te_vec3 rotation) {
    vec3_copy(rotation, collision->rotation);

#if defined(ENGINE_EDITOR)
    if (collision->editor_model != NULL) {
        model_set_rotation(collision->editor_model, rotation);
    }
#endif

    if (collision->world != NULL) {
        update_collision_transform_in_bsp(collision);
    }
}

void
collision_set_scale(te_collision* collision, te_vec3 scale) {
    vec3_copy(scale, collision->scale);

#if defined(ENGINE_EDITOR)
    if (collision->editor_model != NULL) {
        model_set_scale(collision->editor_model, scale);
    }
#endif

    if (collision->world != NULL) {
        update_collision_transform_in_bsp(collision);
    }
}

void
collision_get_position(te_collision* collision, te_vec3 out) {
    vec3_copy(collision->position, out);
}

void
collision_get_rotation(te_collision* collision, te_vec3 out) {
    vec3_copy(collision->rotation, out);
}

void
collision_get_scale(te_collision* collision, te_vec3 out) {
    vec3_copy(collision->scale, out);
}

te_world*
collision_get_world(te_collision* collision) {
    return collision->world;
}

void
collision_set_name(te_collision* collision, const char* name) {
    free(collision->name);
    collision->name = NULL;

    if (name != NULL) {
        const size_t len = strlen(name);
        collision->name = malloc(sizeof(char) * (len + 1));
        memcpy(collision->name, name, sizeof(char) * len);
        collision->name[len] = 0;
    }
}

const char*
collision_get_name(te_collision* collision) {
    return collision->name;
}

void
collision_set_is_serialization_allowed(te_collision* collision, bool enable) {
    collision->is_serialization_allowed = enable;
}

bool
collision_is_serialization_allowed(te_collision* collision) {
    return collision->is_serialization_allowed;
}

const char*
collision_get_type_id(void) {
    return "collision";
}

te_game_object_info* collision_get_game_object_info(void) {
    return type_database_get_type_info(collision_get_type_id())->game_object_info;
}

#if defined(ENGINE_EDITOR)
static void
create_editor_model(te_collision* collision) {
    te_vec4 color;

    if (collision->world == NULL || collision->editor_model != NULL) {
        return;
    }

    collision->editor_model = model_create();

    vec4_set(1.0f, 0.0f, 0.0f, 1.0f, color);

    model_set_is_serialization_allowed(collision->editor_model, false);
    model_set_color(collision->editor_model, color);
    model_set_custom_ptr(collision->editor_model, collision);

    world_spawn_game_object(
        collision->world, collision->editor_model, model_get_game_object_info());

    model_set_position(collision->editor_model, collision->position);
    model_set_rotation(collision->editor_model, collision->rotation);
    model_set_scale(collision->editor_model, collision->scale);
}

static void
destroy_editor_model(te_collision* collision) {
    if (collision->editor_model == NULL || collision->world == NULL) {
        return;
    }

    world_despawn_game_object(
        collision->world, collision->editor_model, model_get_game_object_info());
    model_destroy(collision->editor_model);
    collision->editor_model = NULL;
}
#endif

static void
type_spawn(te_world* world, te_collision* collision) {
    if (collision->world != NULL) {
        log_error(
            __FILE__, __LINE__, "the collision is already spawned in the different world");
        abort();
    }

    world_spawn_game_object(world, collision, collision_get_game_object_info());
}

static void
type_despawn(te_world* world, te_collision* collision) {
    if (collision->world != world) {
        log_error(__FILE__, __LINE__, "the collision is spawned in the different world");
        abort();
    }

    world_despawn_game_object(collision->world, collision, collision_get_game_object_info());
}

static void
on_spawned(te_collision* collision, te_world* world) {
    if (world == collision->world) {
        return;
    }

    if (world == NULL) {
        log_error(__FILE__, __LINE__, "expected world to be valid");
        abort();
    }

    collision->world = world;

#if defined(ENGINE_EDITOR)
    create_editor_model(collision);
#endif

    add_collision_to_bsp(collision);
}

static void
on_despawned(te_collision* collision) {
#if defined(ENGINE_EDITOR)
    if (collision->world != NULL && collision->editor_model != NULL) {
        if (!prv_world_is_being_destroyed(collision->world)) {
            world_despawn_game_object(
                collision->world, collision->editor_model, model_get_game_object_info());
            model_destroy(collision->editor_model);
        }
        collision->editor_model = NULL;
    }
#endif

    if (!prv_world_is_being_destroyed(collision->world)) {
        remove_collision_from_bsp(collision);
    } /* else: BSP will batch remove all collisions left */

    collision->world = NULL;
}

void
collision_register_type(void) {
    te_type_info* info;

    te_game_object_info* goi = malloc(sizeof(te_game_object_info));
    goi->type_id = collision_get_type_id();
    goi->type = TE_GOT_COLLISION;
    goi->set_position = collision_set_position;
    goi->get_position = collision_get_position;
    goi->set_rotation = collision_set_rotation;
    goi->get_rotation = collision_get_rotation;
    goi->set_scale = collision_set_scale;
    goi->get_scale = collision_get_scale;
    goi->get_world = collision_get_world;
    goi->get_name = collision_get_name;
    goi->on_spawned = on_spawned;
    goi->on_despawned = on_despawned;
    goi->destroy = collision_destroy;

    info = type_info_create(
        collision_get_type_id(), collision_create, collision_destroy, type_spawn, type_despawn,
        NULL, goi, collision_is_serialization_allowed);

    type_info_add_vec3_variable(
        info, "position", collision_set_position, collision_get_position);
    type_info_add_vec3_variable(
        info, "rotation", collision_set_rotation, collision_get_rotation);
    type_info_add_vec3_variable(info, "scale", collision_set_scale, collision_get_scale);
    type_info_add_string_variable(info, "name", collision_set_name, collision_get_name);

    type_database_register_type(info);
}
