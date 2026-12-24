#include <world.h>

#include <snprintf.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <game/model.h>
#include <game/camera.h>
#include <game/game_object_info.h>
#include <game/scene_animation.h>
#include <game_manager.h>
#include <io/log.h>
#include <io/config.h>
#include <type_database.h>
#include <render/model_renderer.h>
#include <render/widget_renderer.h>
#include <render/particle_renderer.h>
#include <render/renderer.h>
#include <debug_console.h>
#include <sound_manager.h>
#include <widget/widget.h>
#include <bsp.h>
#include <window.h>
#if defined(ENGINE_DEBUG_TOOLS)
#include <glad/gl.h>
#include <render/gpu_time_section.h>
#endif

#define CONFIG_VAR_NAME_CHILD_MODEL_COUNT "child_model_count"
#define CONFIG_VAR_NAME_HAS_ATTACHED_CAMERA "has_attached_camera"
#define CONFIG_VAR_NAME_CHILD_WIDGET_COUNT "child_widget_count"

#if defined(ENGINE_DEBUG_TOOLS)
static bool
is_gpu_timers_supported(void) {
    /* GL_ARB_occlusion_query adds glGenQueriesARB and GL_ARB_timer_query adds GL_TIMESTAMP so check for both */
    return GLAD_GL_ARB_timer_query == 1 && GLAD_GL_ARB_occlusion_query == 1;
}
#endif

/* world represents several objects: audio system, cameras, game objects and etc. */
struct te_world {
    /* always valid pointer, game manager that owns this world. You should not free/destroy this pointer */
    te_game_manager* game_manager;

    /* NULL if no active camera, do not free/destroy this pointer, the camera will register/unregister itself */
    te_camera* active_camera;

    /* always valid pointer, size of this array is @ref spawned_root_game_object_array_size but the actually
     * used number of elements is @ref spawned_root_game_object_count, if some game object despawned some pointers
     * will be shifted to keep the array valid without any "holes", this array does not shrink
     * but the number of used (valid) elements may decrease,
     * just like @ref spawned_widgets stores only root game objects */
    te_game_object_data* spawned_root_game_objects;

    /* NULL if nothing spawned, size of this array is @ref spawned_widget_count
     * each widget here can have child widgets, this array only stores root widgets */
    te_widget** spawned_widgets;

    /* spawned widgets (from @ref spawned_widgets) that receive input (for example buttons)
     * size of this array is @ref interactable_widget_count */
    te_widget** interactable_widgets;

    /* NULL if nothing spawned, size of this array is @ref spawned_sound_count */
    te_sound** spawned_sounds;

    te_model_renderer* opaque_model_renderer;
    te_model_renderer* transparent_model_renderer;
    te_model_renderer* last_model_renderer;

    te_widget_renderer* widget_renderer;
    te_particle_renderer* particle_renderer;

    /* NULL if not loaded/created */
    te_scene_animation* scene_animation;

    /* may be NULL, item from array @ref interactable_widgets that currently hovered */
    te_widget* hovered_interactable_widget;

    /* always valid */
    te_bsp* bsp;

    /* world name, always valid */
    char* name;

    /* number of spawned game objects (valid elements) in @ref spawned_root_game_objects */
    unsigned int spawned_root_game_object_count;

    /* total number of elements that @ref spawned_root_game_objects can hold */
    unsigned int spawned_root_game_object_array_size;

    /* size of the array @ref spawned_widgets */
    unsigned int spawned_widget_count;

    /* size of the array @ref spawned_sounds */
    unsigned int spawned_sound_count;

    /* size of the array @ref interactable_widgets */
    unsigned int interactable_widget_count;

    /* `true` if the world is currently being destroyed */
    bool is_being_destroyed;

    bool is_currently_adding_from_file;
    bool some_sounds_finished;

#if defined(ENGINE_DEBUG_TOOLS)
    /* GPU time query IDs */
    unsigned int gl_query_draw_models;
    unsigned int gl_query_draw_particles;
    unsigned int gl_query_draw_widgets;
#endif
};

te_world*
prv_world_create(struct te_game_manager* game_manager, const char* name) {
    te_world* world;
    size_t name_len;

    if (name == NULL) {
        log_error(__FILE__, __LINE__, "world name must not be NULL");
        abort();
    }

    world = malloc(sizeof(te_world));

    world->game_manager = game_manager;

    world->active_camera = NULL;

    world->scene_animation = NULL;

    world->spawned_widgets = NULL;
    world->spawned_widget_count = 0;

    world->spawned_sounds = NULL;
    world->spawned_sound_count = 0;

    world->some_sounds_finished = false;
    world->is_currently_adding_from_file = false;

    world->bsp = bsp_create();

    world->interactable_widgets = NULL;
    world->hovered_interactable_widget = NULL;
    world->interactable_widget_count = 0;

    world->spawned_root_game_object_count = 0;
    world->spawned_root_game_object_array_size = 128;
    world->spawned_root_game_objects =
        malloc(sizeof(te_game_object_data) * world->spawned_root_game_object_array_size);

    world->opaque_model_renderer = model_renderer_create(128, 128);
    world->transparent_model_renderer = model_renderer_create(4, 4);
    world->last_model_renderer = model_renderer_create(1, 2);
    world->widget_renderer = widget_renderer_create(game_manager_get_renderer(game_manager));
    world->particle_renderer =
        particle_renderer_create(game_manager_get_renderer(game_manager));
    world->is_being_destroyed = false;

    /* copy name */
    name_len = strlen(name);
    world->name = malloc(sizeof(char) * (name_len + 1));
    memcpy(world->name, name, name_len);
    world->name[name_len] = 0;

#if defined(ENGINE_DEBUG_TOOLS)
    if (is_gpu_timers_supported()) {
        glGenQueriesARB(1, &world->gl_query_draw_models);
        glGenQueriesARB(1, &world->gl_query_draw_particles);
        glGenQueriesARB(1, &world->gl_query_draw_widgets);
    }

    /* init timers */
    GPU_TIME_SECTION_BEGIN(world->gl_query_draw_models);
    GPU_TIME_SECTION_END;
    GPU_TIME_SECTION_BEGIN(world->gl_query_draw_particles);
    GPU_TIME_SECTION_END;
    GPU_TIME_SECTION_BEGIN(world->gl_query_draw_widgets);
    GPU_TIME_SECTION_END;
#endif

    return world;
}

void
prv_world_destroy(te_world* world) {
    unsigned int i;

    world->is_being_destroyed = true;

    if (world->scene_animation != NULL) {
        scene_animation_stop(world->scene_animation);
        prv_scene_animation_destroy(world->scene_animation);
        world->scene_animation = NULL;
    }

    /* despawn and destroy world objects */
    {
        /* game objects */
        for (i = 0; i < world->spawned_root_game_object_count; i++) {
            te_game_object_data* data = &world->spawned_root_game_objects[i];
            data->info->on_despawned(data->object);
            data->info->destroy(data->object);
        }
        free(world->spawned_root_game_objects);

        /* widgets */
        while (world->spawned_widget_count > 0) {
            te_widget* widget = world->spawned_widgets[world->spawned_widget_count - 1];
            world->spawned_widget_count -= 1;
            prv_widget_on_despawned(widget);
            widget_destroy(widget);
        }
        free(world->spawned_widgets);
        if (world->interactable_widget_count > 0) {
            log_error(
                __FILE__, __LINE__,
                "all widgets of a world were destroyed but there are still some "
                "interactable widgets registered");
            abort();
        }
        free(world->interactable_widgets);

        /* sounds */
        for (i = 0; i < world->spawned_sound_count; i++) {
            sound_destroy(world->spawned_sounds[i]);
        }
        free(world->spawned_sounds);
    }

    free(world->name);
    model_renderer_destroy(world->opaque_model_renderer);
    model_renderer_destroy(world->transparent_model_renderer);
    model_renderer_destroy(world->last_model_renderer);
    widget_renderer_destroy(world->widget_renderer);
    particle_renderer_destroy(world->particle_renderer);

    bsp_destroy(world->bsp);

#if defined(ENGINE_DEBUG_TOOLS)
    if (is_gpu_timers_supported()) {
        glDeleteQueriesARB(1, &world->gl_query_draw_models);
        glDeleteQueriesARB(1, &world->gl_query_draw_particles);
        glDeleteQueriesARB(1, &world->gl_query_draw_widgets);
    }
#endif

    free(world);
}

te_scene_animation*
world_create_scene_animation(te_world* world, const char* relative_path_to_load) {
    if (world->scene_animation != NULL) {
        prv_scene_animation_destroy(world->scene_animation);
        world->scene_animation = NULL;
    }

    world->scene_animation = prv_scene_animation_create(world, relative_path_to_load);
    return world->scene_animation;
}

te_scene_animation*
world_get_scene_animation(te_world* world) {
    return world->scene_animation;
}

bool
prv_world_is_being_destroyed(te_world* world) {
    return world->is_being_destroyed;
}

bool
prv_world_is_currently_adding_objects(te_world* world) {
    return world->is_currently_adding_from_file;
}

void
prv_world_on_window_size_changed(te_world* world) {
    unsigned int i;

    if (world->active_camera == NULL) {
        return;
    }

    for (i = 0; i < world->spawned_widget_count; i++) {
        prv_widget_on_window_size_changed(world->spawned_widgets[i]);
    }
}

void
prv_world_add_root_game_object_no_notify(
    te_world* world, void* game_object, struct te_game_object_info* info,
    bool ignore_if_already_added) {
    unsigned int i;

    if (ignore_if_already_added) {
        for (i = 0; i < world->spawned_root_game_object_count; i++) {
            if (world->spawned_root_game_objects[i].object == game_object) {
                return;
            }
        }
    }

    if (world->spawned_root_game_object_count == world->spawned_root_game_object_array_size) {
        /* expand array */
        const unsigned int grow_size = 128;
        te_game_object_data* new_items = malloc(
            sizeof(te_game_object_data)
            * (world->spawned_root_game_object_array_size + grow_size));
        memcpy(
            new_items, world->spawned_root_game_objects,
            sizeof(te_game_object_data) * world->spawned_root_game_object_count);

        free(world->spawned_root_game_objects);
        world->spawned_root_game_objects = new_items;
        world->spawned_root_game_object_array_size += grow_size;
    }

    world->spawned_root_game_objects[world->spawned_root_game_object_count].object =
        game_object;
    world->spawned_root_game_objects[world->spawned_root_game_object_count].info = info;
    world->spawned_root_game_object_count += 1;
}

void
prv_world_remove_root_game_object_no_notify(
    te_world* world, void* game_object, bool must_exist_in_array) {
    /* find object */
    unsigned int idx = 0;
    bool found = false;
    unsigned int i;
    for (i = 0; i < world->spawned_root_game_object_count; i++) {
        if (world->spawned_root_game_objects[i].object != game_object) {
            continue;
        }

        idx = i;
        found = true;
        break;
    }
    if (!found) {
        if (must_exist_in_array) {
            log_error(
                __FILE__, __LINE__,
                "unable to despawn the specified game object: the object was not spawned "
                "previously or is a child object (despawn root "
                "object to despawn child objects or detach child object from parent first, "
                "then despawn the game object)");
            abort();
        } else {
            return;
        }
    }

    /* if have only 1 item or removing last item then nothing to move */
    if (world->spawned_root_game_object_count > 1
        && idx < world->spawned_root_game_object_count - 1) {
        /* because we don't care about item order in the array we can just do this */
        memcpy(
            world->spawned_root_game_objects + idx,
            world->spawned_root_game_objects + (world->spawned_root_game_object_count - 1),
            sizeof(te_game_object_data));
    }

    world->spawned_root_game_object_count -= 1;
}

void
prv_world_add_root_widget_no_notify(
    te_world* world, struct te_widget* widget, bool check_if_already_added) {
    te_widget** new_widgets;
    unsigned int i;

    if (check_if_already_added) {
        for (i = 0; i < world->spawned_widget_count; i++) {
            if (world->spawned_widgets[i] == widget) {
                return;
            }
        }
    }

    new_widgets = malloc(sizeof(te_widget*) * (world->spawned_widget_count + 1));
    memcpy(
        new_widgets, world->spawned_widgets, sizeof(te_widget*) * world->spawned_widget_count);

    free(world->spawned_widgets);
    world->spawned_widgets = new_widgets;

    world->spawned_widgets[world->spawned_widget_count] = widget;
    world->spawned_widget_count += 1;
}

void
prv_world_remove_root_widget_no_notify(
    te_world* world, struct te_widget* widget, bool must_exist_in_array) {
    if (world->spawned_widget_count == 1) {
        if (world->spawned_widgets[0] != widget) {
            if (must_exist_in_array) {
                log_error(
                    __FILE__, __LINE__, "expected the widget to be spawned in this world");
                abort();
            } else {
                return;
            }
        }
        free(world->spawned_widgets);
        world->spawned_widgets = NULL;
        world->spawned_widget_count = 0;
    } else {
        te_widget** new_widgets;

        unsigned int i = 0;
        bool found = false;
        for (; i < world->spawned_widget_count; i++) {
            if (world->spawned_widgets[i] != widget) {
                continue;
            }

            found = true;
            break;
        }
        if (!found) {
            if (must_exist_in_array) {
                log_error(
                    __FILE__, __LINE__,
                    "unable to despawn the specified widget: the widget was not spawned "
                    "previously or is a child widget "
                    "(despawn root widget to despawn child widgets or detach child "
                    "widget from parent first, then despawn "
                    "the widget)");
                abort();
            } else {
                return;
            }
        }

        new_widgets = malloc(sizeof(te_widget*) * (world->spawned_widget_count - 1));
        memcpy(new_widgets, world->spawned_widgets, sizeof(te_widget*) * i);
        memcpy(
            new_widgets + i, world->spawned_widgets + (i + 1),
            sizeof(te_widget*) * (world->spawned_widget_count - i - 1));

        free(world->spawned_widgets);
        world->spawned_widgets = new_widgets;
        world->spawned_widget_count -= 1;
    }
}

const char*
world_get_name(te_world* world) {
    return world->name;
}

void
world_set_active_camera(te_world* world, te_camera* camera) {
    if (world->active_camera == camera) {
        return;
    }

    if (camera_get_world(camera) != world) {
        log_error(
            __FILE__, __LINE__,
            "in order to make a camera active in the world you first need to spawn the "
            "camera in the world");
        abort();
    }

    if (world->active_camera != NULL) {
        prv_camera_on_deactivated(world->active_camera);
    }

    world->active_camera = camera;
    prv_camera_on_active(world->active_camera);
}

void
prv_world_tick(te_world* world) {
    unsigned int i;
#if defined(ENGINE_DEBUG_TOOLS)
    te_debug_stats* debug_stats = prv_debug_console_get_stats();

    /* use addition not assignment to count the total across all worlds */
    debug_stats->bsp_node_count += bsp_get_node_count(world->bsp);

    if (bsp_get_max_depth(world->bsp) > debug_stats->bsp_max_depth) {
        debug_stats->bsp_max_depth = bsp_get_max_depth(world->bsp);
    }
#endif

    /* world handles "fire and forget" sounds and if they were stopped/paused (not finished) they should be destroyed */
    for (i = 0; i < world->spawned_sound_count; i++) {
        if (!sound_is_playing(world->spawned_sounds[i])) {
            world->some_sounds_finished = true;
            break;
        }
    }

    if (world->some_sounds_finished) {
        te_sound** new_sounds;

        /* for now this silly cleanup implementation is enough */
        for (i = 0; i < world->spawned_sound_count;) {
            if (!sound_is_finished_playing(world->spawned_sounds[i])
                && sound_is_playing(world->spawned_sounds[i])) {
                i += 1;
                continue;
            }

            sound_destroy(world->spawned_sounds[i]);

            if (world->spawned_sound_count == 1) {
                world->spawned_sound_count = 0;
                free(world->spawned_sounds);
                world->spawned_sounds = NULL;
                break;
            }

            new_sounds = malloc(sizeof(te_sound*) * (world->spawned_sound_count - 1));
            memcpy(new_sounds, world->spawned_sounds, sizeof(te_sound*) * i);
            memcpy(
                new_sounds + i, world->spawned_sounds + (i + 1),
                sizeof(te_sound*) * (world->spawned_sound_count - i - 1));

            free(world->spawned_sounds);
            world->spawned_sounds = new_sounds;

            world->spawned_sound_count -= 1;
        }

        /* even if some sound will end right here (and we will overwrite the flag)
         * we will recheck all sounds again next time some sound is finished
         * moreover we will destroy all left sounds in world destroy so it's fine for now */
        world->some_sounds_finished = false;
    }
}

static void
on_sound_finished_audio_thread(void* user_data, te_sound* sound) {
    te_world* world;

    (void)sound;

    world = user_data;
    if (prv_world_is_being_destroyed(world)) {
        return;
    }
    world->some_sounds_finished = true;
}

void
world_play_fire_and_forget_sound_2d(te_world* world, te_sound* sound) {
    te_sound** new_sounds = malloc(sizeof(te_sound*) * (world->spawned_sound_count + 1));
    memcpy(new_sounds, world->spawned_sounds, sizeof(te_sound*) * world->spawned_sound_count);

    free(world->spawned_sounds);
    world->spawned_sounds = new_sounds;

    world->spawned_sounds[world->spawned_sound_count] = sound;

    world->spawned_sound_count += 1;

    prv_sound_set_on_finished_callback_audio_thread(
        sound, world, on_sound_finished_audio_thread);
    sound_play(sound, true);
}

void
world_play_fire_and_forget_sound_3d(
    te_world* world, struct te_sound* sound, te_vec3 world_position) {
    te_sound** new_sounds = malloc(sizeof(te_sound*) * (world->spawned_sound_count + 1));
    memcpy(new_sounds, world->spawned_sounds, sizeof(te_sound*) * world->spawned_sound_count);

    free(world->spawned_sounds);
    world->spawned_sounds = new_sounds;

    world->spawned_sounds[world->spawned_sound_count] = sound;

    world->spawned_sound_count += 1;

    prv_sound_set_on_finished_callback_audio_thread(
        sound, world, on_sound_finished_audio_thread);

    sound_set_3d_position(sound, world_position);
    sound_play(sound, true);
}

te_bsp*
world_get_bsp(te_world* world) {
    return world->bsp;
}

static void
prv_save_widget_recursive(te_config* config, te_widget* widget) {
    const te_type_info* type_info;
    te_widget** child_widgets;
    unsigned int i;
    unsigned int section_idx;
    unsigned int count;

    if (!widget_is_serialization_allowed(widget)) {
        return;
    }

    type_info = type_database_get_type_info(widget_get_owner_type_id(widget));
    section_idx = type_info_save_to_config(type_info, config, widget_get_owner(widget));

    child_widgets = widget_get_child_widgets(widget, &count);
    if (count == 0) {
        return;
    }

    /* don't count non serializable children */
    for (i = 0; i < count; i++) {
        if (!widget_is_serialization_allowed(child_widgets[i])) {
            count -= 1;
        }
    }

    config_section_set_uint(config, section_idx, CONFIG_VAR_NAME_CHILD_WIDGET_COUNT, count);

    for (i = 0; i < count; i++) {
        te_widget* widget = child_widgets[i];
        prv_save_widget_recursive(config, widget);
    }
    free(child_widgets);
}

void
world_save_to_file(te_world* world, const char* relative_path, bool write_light_params) {
    const te_type_info* camera_type_info;
    te_config* config;

    if (world->scene_animation != NULL) {
        const char* anim_path = scene_animation_get_relative_path(world->scene_animation);
        if (anim_path != NULL) {
            scene_animation_save(world->scene_animation, anim_path);
        } else {
            char* path;

            int len = snprintf(NULL, 0, "%s.scene_anim.txt", relative_path);
            if (len < 0) {
                log_error(__FILE__, __LINE__, "snprintf error");
                abort();
            }
            path = malloc(sizeof(char) * ((size_t)len + 1));
            snprintf(path, (size_t)len + 1, "%s.scene_anim.txt", relative_path);

            scene_animation_save(world->scene_animation, path);
            free(path);
        }
    }

    config = config_create();

    if (write_light_params) {
        te_light_params* light_params =
            renderer_get_light_params(game_manager_get_renderer(world->game_manager));
        const unsigned int section_idx = config_create_section(config, "light_params");
        config_section_set_float_array(
            config, section_idx, "directional_light_color",
            light_params->directional_light_color, 4);
        config_section_set_float_array(
            config, section_idx, "directional_light_direction",
            light_params->directional_light_direction, 3);
        config_section_set_float_array(
            config, section_idx, "point_light_color", light_params->point_light_color, 4);
        config_section_set_float_array(
            config, section_idx, "point_light_pos_and_dist",
            light_params->point_light_pos_and_dist, 4);
        config_section_set_float_array(
            config, section_idx, "ambient_light_color", light_params->ambient_light_color, 3);
        config_section_set_float_array(
            config, section_idx, "clear_color", light_params->clear_color, 3);
        config_section_set_float_array(
            config, section_idx, "distance_fog_color", light_params->distance_fog_color, 3);
        config_section_set_float_array(
            config, section_idx, "distance_fog_range", light_params->distance_fog_range, 2);
    }

    camera_type_info = type_database_get_type_info(camera_get_type_id());
    if (camera_type_info == NULL) {
        log_error(__FILE__, __LINE__, "expected camera type info to be valid");
        abort();
    }

    /* save game objects */
    if (world->spawned_root_game_object_count > 0) {
        unsigned int idx;
        unsigned int section_idx;

        for (idx = 0; idx < world->spawned_root_game_object_count; idx++) {
            te_game_object_data* data = &world->spawned_root_game_objects[idx];

            const te_type_info* type_info = type_database_get_type_info(data->info->type_id);
            if (type_info == NULL) {
                continue;
            }

            if (!type_info->is_serialization_allowed(data->object)) {
                continue;
            }

            section_idx = type_info_save_to_config(type_info, config, data->object);

            if (data->info->type == TE_GOT_MODEL) {
                /* special case for models */
                te_model* model = data->object;
                te_camera* attached_camera;
                unsigned int child_idx;

                const unsigned int child_model_count = model_get_child_model_count(model);
                config_section_set_uint(
                    config, section_idx, CONFIG_VAR_NAME_CHILD_MODEL_COUNT, child_model_count);

                attached_camera = model_get_attached_camera(model);
                if (attached_camera != NULL) {
                    config_section_set_bool(
                        config, section_idx, CONFIG_VAR_NAME_HAS_ATTACHED_CAMERA, true);
                    (void)type_info_save_to_config(camera_type_info, config, attached_camera);
                }

                for (child_idx = 0; child_idx < child_model_count; child_idx++) {
                    (void)type_info_save_to_config(
                        type_info, config, model_get_child_model(model, child_idx));
                }
            }
        }
    }

    /* spawn widgets */
    if (world->spawned_widget_count > 0) {
        unsigned int widget_idx;
        for (widget_idx = 0; widget_idx < world->spawned_widget_count; widget_idx++) {
            te_widget* widget = world->spawned_widgets[widget_idx];
            prv_save_widget_recursive(config, widget);
        }
    }

    config_save(config, relative_path, true, false);
    config_destroy(config);
}

static void
prv_load_child_widgets_recursive(
    const char* relative_path, te_config* config, unsigned int section_count,
    te_widget* parent_widget, unsigned int parent_child_count, unsigned int* section_idx) {
    const char* id;
    const te_type_info* type_info;
    te_widget* child_widget;
    void* widget_owner;
    unsigned int count;
    unsigned int child_idx;
    for (child_idx = 0; child_idx < parent_child_count; child_idx++) {
        if ((*section_idx) >= section_count) {
            log_error_fmt(
                __FILE__, __LINE__,
                "unexpected end of file \"%s\", have %u sections while expected to have "
                "more",
                relative_path, section_count);
            abort();
        }

        id = config_section_get_name(config, (*section_idx));
        type_info = type_database_get_type_info(id);
        widget_owner = type_info->create();

        type_info_load_from_config(type_info, config, (*section_idx), widget_owner);
        if (type_info->get_widget == NULL) {
            log_error(__FILE__, __LINE__, "expected a child object to be a widget");
            abort();
        }
        child_widget = type_info->get_widget(widget_owner);
        widget_set_parent(child_widget, parent_widget);

        count = config_section_get_uint(
            config, (*section_idx), CONFIG_VAR_NAME_CHILD_WIDGET_COUNT, 0);

        (*section_idx) += 1;

        if (count > 0) {
            prv_load_child_widgets_recursive(
                relative_path, config, section_count, child_widget, count, section_idx);
        }
    }
}

void
world_add_from_file(te_world* world, const char* relative_path, bool load_light_params) {
    te_vec3 offset;
    vec3_zero(offset);
    world_add_from_file_with_offset(world, relative_path, load_light_params, offset);
}

static void
load_vec_from_config(
    te_config* config, unsigned int section_idx, const char* key, unsigned int comp_count,
    float* target) {
    unsigned int i;
    unsigned int count;
    float* array = config_section_get_float_array(config, section_idx, key, &count);
    if (count == 0) {
        log_error_fmt(
            __FILE__, __LINE__, "expected to find the value \"%s\" in the config", key);
        abort();
    } else if (count != comp_count) {
        log_error_fmt(
            __FILE__, __LINE__,
            "unexpected array size found in the config, expected %u but found %u", comp_count,
            count);
        abort();
    }

    for (i = 0; i < comp_count; i++) {
        target[i] = array[i];
    }
}

void
world_add_from_file_with_offset(
    te_world* world, const char* relative_path, bool load_light_params,
    te_vec3 location_offset) {
    const te_type_info* model_type_info = type_database_get_type_info(model_get_type_id());
    const te_type_info* camera_type_info = type_database_get_type_info(camera_get_type_id());

    te_config* config = config_load(relative_path, true);

    const unsigned int section_count = config_get_section_count(config);
    unsigned int section_idx = 0;

    if (section_count == 0) {
        log_error(__FILE__, __LINE__, "expected world file to have at least 1 section");
        abort();
    }

    /* load lighting data */
    if (strcmp(config_section_get_name(config, section_idx), "light_params") == 0) {
        if (load_light_params) {
            te_light_params* light_params =
                renderer_get_light_params(game_manager_get_renderer(world->game_manager));

            load_vec_from_config(
                config, section_idx, "directional_light_color", 4,
                light_params->directional_light_color);
            load_vec_from_config(
                config, section_idx, "directional_light_direction", 3,
                light_params->directional_light_direction);
            load_vec_from_config(
                config, section_idx, "point_light_color", 4, light_params->point_light_color);
            load_vec_from_config(
                config, section_idx, "point_light_pos_and_dist", 4,
                light_params->point_light_pos_and_dist);
            load_vec_from_config(
                config, section_idx, "ambient_light_color", 3,
                light_params->ambient_light_color);
            load_vec_from_config(
                config, section_idx, "clear_color", 3, light_params->clear_color);
            load_vec_from_config(
                config, section_idx, "distance_fog_color", 3,
                light_params->distance_fog_color);
            load_vec_from_config(
                config, section_idx, "distance_fog_range", 2,
                light_params->distance_fog_range);
        }
        section_idx += 1;
    }

    world->is_currently_adding_from_file = true;

    /* load world objects */
    for (; section_idx < section_count;) {
        const char* id = config_section_get_name(config, section_idx);
        const te_type_info* type_info = type_database_get_type_info(id);
        unsigned int child_model_count;
        unsigned int child_widget_count;
        bool has_attached_camera;

        void* obj = type_info->create();
        type_info_load_from_config(type_info, config, section_idx, obj);

        child_model_count =
            config_section_get_uint(config, section_idx, CONFIG_VAR_NAME_CHILD_MODEL_COUNT, 0);
        has_attached_camera = config_section_get_bool(
            config, section_idx, CONFIG_VAR_NAME_HAS_ATTACHED_CAMERA, false);
        child_widget_count = config_section_get_uint(
            config, section_idx, CONFIG_VAR_NAME_CHILD_WIDGET_COUNT, 0);
        section_idx += 1;

        /* apply offset (only apply to root objects, child/attached objects will be affected) */
        if (type_info->game_object_info != NULL) {
            te_game_object_info* game_obj_info = type_info->game_object_info;
            if (game_obj_info->set_position != NULL && game_obj_info->get_position != NULL) {
                te_vec3 pos;
                game_obj_info->get_position(obj, pos);
                vec3_add(pos, location_offset, pos);
                game_obj_info->set_position(obj, pos);
            }
        }

        if (type_info->game_object_info != NULL
            && type_info->game_object_info->type == TE_GOT_MODEL) {
            unsigned int child_idx;
            te_model* child_model;
            te_model* model = obj;

            if (has_attached_camera) {
                te_camera* camera;

                if (section_idx >= section_count) {
                    log_error_fmt(
                        __FILE__, __LINE__,
                        "unexpected end of file \"%s\", have %u sections while expected to "
                        "have more",
                        relative_path, section_count);
                    abort();
                }
                camera = camera_create();
                type_info_load_from_config(camera_type_info, config, section_idx, camera);
                model_attach_camera(model, camera);
                section_idx += 1;
            }

            for (child_idx = 0; child_idx < child_model_count; child_idx++) {
                if (section_idx >= section_count) {
                    log_error_fmt(
                        __FILE__, __LINE__,
                        "unexpected end of file \"%s\", have %u sections while expected to "
                        "have more",
                        relative_path, section_count);
                    abort();
                }
                child_model = model_create();
                type_info_load_from_config(model_type_info, config, section_idx, child_model);
                model_set_parent(child_model, model, model_get_parent_bone_idx(child_model));
                section_idx += 1;
            }
        } else if (child_widget_count > 0) {
            te_widget* widget;
            if (type_info->get_widget == NULL) {
                log_error(
                    __FILE__, __LINE__,
                    "found widget section that specified child count but the type does "
                    "not have widget conversion function set");
                abort();
            }
            widget = type_info->get_widget(obj);
            prv_load_child_widgets_recursive(
                relative_path, config, section_count, widget, child_widget_count,
                &section_idx);
        }

        type_info->spawn(world, obj);
    }

    world->is_currently_adding_from_file = false;

    config_destroy(config);
}

te_camera*
world_get_active_camera(te_world* world) {
    return world->active_camera;
}

bool
world_get_cursor_relative_pos(te_world* world, te_vec2 cursor_pos) {
    te_camera* camera;
    te_vec4 viewport;
    unsigned int window_width;
    unsigned int window_height;

    te_window* window = game_manager_get_window(world_get_game_manager(world));

    window_get_cursor_position(window, &cursor_pos[0], &cursor_pos[1]);

    window_get_size(window, &window_width, &window_height);

    cursor_pos[0] /= (float)window_width;
    cursor_pos[1] /= (float)window_height;

    camera = world_get_active_camera(world);
    if (camera == NULL) {
        return false;
    }

    camera_get_viewport(camera, viewport);

    if (cursor_pos[0] < viewport[0] || cursor_pos[1] < viewport[1]
        || cursor_pos[0] > viewport[0] + viewport[2]
        || cursor_pos[1] > viewport[1] + viewport[3]) {
        /* outside of the game viewport */
        return false;
    }

    /* remap to viewport */
    vec2_sub(cursor_pos, viewport, cursor_pos);
    vec2_div(cursor_pos, &viewport[2], cursor_pos);

    return true;
}

te_game_object_data*
world_get_root_game_objects(te_world* world, unsigned int* count) {
    te_game_object_data* out;

    (*count) = world->spawned_root_game_object_count;
    out = malloc(sizeof(te_game_object_data) * (*count));
    memcpy(out, world->spawned_root_game_objects, sizeof(te_game_object_data) * (*count));
    return out;
}

te_widget**
world_get_widgets(te_world* world, unsigned int* count) {
    te_widget** out;

    (*count) = world->spawned_widget_count;
    out = malloc(sizeof(te_widget*) * (*count));
    memcpy(out, world->spawned_widgets, sizeof(te_widget*) * (*count));
    return out;
}

te_model_renderer*
world_get_opaque_model_renderer(te_world* world) {
    return world->opaque_model_renderer;
}

te_model_renderer*
world_get_transparent_model_renderer(te_world* world) {
    return world->transparent_model_renderer;
}

te_model_renderer*
world_get_last_model_renderer(te_world* world) {
    return world->last_model_renderer;
}

te_widget_renderer*
world_get_widget_renderer(te_world* world) {
    return world->widget_renderer;
}

te_particle_renderer*
world_get_particle_renderer(te_world* world) {
    return world->particle_renderer;
}

struct te_game_manager*
world_get_game_manager(te_world* world) {
    return world->game_manager;
}

void
world_spawn_game_object(te_world* world, void* game_object, te_game_object_info* info) {
    te_world* old_obj_world;

    if (world->is_being_destroyed) {
        return;
    }

    old_obj_world = info->get_world(game_object);
    if (old_obj_world != NULL) {
        if (old_obj_world == world) {
            log_error(__FILE__, __LINE__, "the game object is already spawned in this world");
            abort();
        } else {
            log_error(
                __FILE__, __LINE__,
                "the specified game object cannot be spawned in this world because the "
                "game object "
                "must be first despawned from the world it currently resides in");
            abort();
        }
    }

#if defined(DEBUG)
    prv_world_add_root_game_object_no_notify(world, game_object, info, true);
#else
    prv_world_add_root_game_object_no_notify(world, game_object, info, false);
#endif

    info->on_spawned(game_object, world);
}

void
world_despawn_game_object(te_world* world, void* game_object, te_game_object_info* info) {
    te_world* obj_world = info->get_world(game_object);
    if (obj_world != world) {
        log_error(
            __FILE__, __LINE__,
            "the specified model cannot be despawned from this world as it's not "
            "spawned in this world");
        abort();
    }

    prv_world_remove_root_game_object_no_notify(world, game_object, true);

    info->on_despawned(game_object);
}

void
world_spawn_widget(te_world* world, struct te_widget* widget) {
    te_world* old_widget_world;

    if (world->is_being_destroyed) {
        return;
    }

    old_widget_world = widget_get_world(widget);
    if (old_widget_world != NULL) {
        if (old_widget_world == world) {
            log_error(__FILE__, __LINE__, "the widget is already spawned in this world");
            abort();
        } else {
            log_error(
                __FILE__, __LINE__,
                "the specified widget cannot be spawned in this world because the widget "
                "must be first despawned from the world it currently resides in");
            abort();
        }
    }

#if defined(DEBUG)
    prv_world_add_root_widget_no_notify(world, widget, true);
#else
    prv_world_add_root_widget_no_notify(world, widget, false);
#endif
    prv_widget_on_spawned(widget, world);
}

void
world_despawn_widget(te_world* world, te_widget* widget) {
    if (widget_get_world(widget) != world) {
        log_error(
            __FILE__, __LINE__,
            "the specified widget cannot be despawned from this world as it's not "
            "spawned in this world");
        abort();
    }

    prv_world_remove_root_widget_no_notify(world, widget, true);
    prv_widget_on_despawned(widget);
}

void
prv_world_add_interactable_widget(te_world* world, te_widget* widget) {
    te_widget** new_widgets =
        malloc(sizeof(te_widget*) * (world->interactable_widget_count + 1));
    memcpy(
        new_widgets, world->interactable_widgets,
        sizeof(te_widget*) * world->interactable_widget_count);

    free(world->interactable_widgets);
    world->interactable_widgets = new_widgets;

    world->interactable_widgets[world->interactable_widget_count] = widget;
    world->interactable_widget_count += 1;
}

void
prv_world_remove_interactable_widget(te_world* world, te_widget* widget) {
    if (widget == world->hovered_interactable_widget) {
        world->hovered_interactable_widget = NULL;
    }

    if (world->interactable_widget_count == 1) {
        free(world->interactable_widgets);
        world->interactable_widgets = NULL;
        world->interactable_widget_count = 0;
    } else {
        te_widget** new_widgets;
        unsigned int i = 0;
        bool found = false;
        for (; i < world->interactable_widget_count; i++) {
            if (world->interactable_widgets[i] != widget) {
                continue;
            }

            found = true;
            break;
        }
        if (!found) {
            log_error(__FILE__, __LINE__, "unable to find the specified widget");
            abort();
        }

        new_widgets = malloc(sizeof(te_widget*) * (world->interactable_widget_count - 1));
        memcpy(new_widgets, world->interactable_widgets, sizeof(te_widget*) * i);
        memcpy(
            new_widgets + i, world->interactable_widgets + (i + 1),
            sizeof(te_widget*) * (world->interactable_widget_count - i - 1));

        free(world->interactable_widgets);
        world->interactable_widgets = new_widgets;
        world->interactable_widget_count -= 1;
    }
}

void
prv_world_interactable_widget_pos_size_changed(te_world* world) {
    te_vec2 cursor_pos;
    if (!world_get_cursor_relative_pos(world, cursor_pos)) {
        return;
    }

    prv_world_on_mouse_moved(world, cursor_pos);
}

void
prv_world_on_mouse_cursor_captured(te_world* world, bool captured, float cursor_pos[2]) {
    if (captured) {
        if (world->hovered_interactable_widget != NULL) {
            prv_widget_on_cursor_left(world->hovered_interactable_widget, cursor_pos);
            world->hovered_interactable_widget = NULL;
        }
    } else {
        prv_world_on_mouse_moved(world, cursor_pos);
    }
}

void
prv_world_on_mouse_moved(te_world* world, float cursor_pos[2]) {
    te_vec2 pos;
    te_vec2 size;
    unsigned int i;

    /* notify widgets */
    te_window* window = game_manager_get_window(world->game_manager);
    if (window_is_mouse_captured(window)) {
        return;
    }

    for (i = 0; i < world->interactable_widget_count; i++) {
        widget_get_screen_position(world->interactable_widgets[i], pos);
        if (pos[0] > cursor_pos[0] || pos[1] > cursor_pos[1]) {
            continue;
        }

        widget_get_screen_size(world->interactable_widgets[i], size);
        if (cursor_pos[0] > pos[0] + size[0] || cursor_pos[1] > pos[1] + size[1]) {
            continue;
        }

        if (world->hovered_interactable_widget == NULL) {
            world->hovered_interactable_widget = world->interactable_widgets[i];
            prv_widget_on_cursor_entered(world->hovered_interactable_widget, cursor_pos);
        } else {
            if (world->hovered_interactable_widget != world->interactable_widgets[i]) {
                prv_widget_on_cursor_left(world->hovered_interactable_widget, cursor_pos);

                world->hovered_interactable_widget = world->interactable_widgets[i];
                prv_widget_on_cursor_entered(world->hovered_interactable_widget, cursor_pos);
            } else {
                prv_widget_on_hovered_cursor_moved(
                    world->hovered_interactable_widget, cursor_pos);
            }
        }

        return;
    }

    if (world->hovered_interactable_widget != NULL) {
        prv_widget_on_cursor_left(world->hovered_interactable_widget, cursor_pos);
        world->hovered_interactable_widget = NULL;
    }
}

bool
prv_world_on_mouse_button_pressed(
    te_world* world, enum te_mouse_button button, float cursor_pos[2]) {
    te_vec2 pos;
    te_vec2 size;
    unsigned int i;

    /* notify widgets */
    te_window* window = game_manager_get_window(world->game_manager);
    if (window_is_mouse_captured(window)) {
        return false;
    }

    for (i = 0; i < world->interactable_widget_count; i++) {
        widget_get_screen_position(world->interactable_widgets[i], pos);
        if (pos[0] > cursor_pos[0] || pos[1] > cursor_pos[1]) {
            continue;
        }

        widget_get_screen_size(world->interactable_widgets[i], size);
        if (cursor_pos[0] > pos[0] + size[0] || cursor_pos[1] > pos[1] + size[1]) {
            continue;
        }

        prv_widget_on_mouse_button_pressed(world->interactable_widgets[i], button, cursor_pos);
        return true;
    }

    return false;
}

bool
prv_world_on_mouse_button_released(
    te_world* world, enum te_mouse_button button, float cursor_pos[2]) {
    te_vec2 pos;
    te_vec2 size;
    unsigned int i;

    /* notify widgets */
    te_window* window = game_manager_get_window(world->game_manager);
    if (window_is_mouse_captured(window)) {
        return false;
    }

    for (i = 0; i < world->interactable_widget_count; i++) {
        widget_get_screen_position(world->interactable_widgets[i], pos);
        if (pos[0] > cursor_pos[0] || pos[1] > cursor_pos[1]) {
            continue;
        }

        widget_get_screen_size(world->interactable_widgets[i], size);
        if (cursor_pos[0] > pos[0] + size[0] || cursor_pos[1] > pos[1] + size[1]) {
            continue;
        }

        prv_widget_on_mouse_button_released(
            world->interactable_widgets[i], button, cursor_pos);
        return true;
    }

    return false;
}

void
prv_world_on_keyboard_input_text(te_world* world, const char* text) {
    if (world->hovered_interactable_widget == NULL) {
        return;
    }

    prv_widget_on_keyboard_input_text(world->hovered_interactable_widget, text);
}

void
prv_world_on_keyboard_input(te_world* world, enum te_keyboard_button button, bool is_repeat) {
    /* don't care if repeat or not for UI */
    (void)is_repeat;

    if (world->hovered_interactable_widget == NULL) {
        return;
    }

    prv_widget_on_keyboard_input(world->hovered_interactable_widget, button);
}

void
prv_world_on_input_source_changed(te_world* world) {
    if (world->hovered_interactable_widget != NULL) {
        te_vec2 cursor_pos;
        unsigned int window_width;
        unsigned int window_height;

        te_window* window = game_manager_get_window(world->game_manager);

        window_get_cursor_position(window, &cursor_pos[0], &cursor_pos[1]);

        window_get_size(window, &window_width, &window_height);

        cursor_pos[0] /= (float)window_width;
        cursor_pos[1] /= (float)window_height;

        prv_widget_on_cursor_left(world->hovered_interactable_widget, cursor_pos);
        world->hovered_interactable_widget = NULL;
    }
}

#if defined(ENGINE_DEBUG_TOOLS)
unsigned int
prv_world_get_gl_query_draw_models(te_world* world) {
    return world->gl_query_draw_models;
}

unsigned int
prv_world_get_gl_query_draw_particles(te_world* world) {
    return world->gl_query_draw_particles;
}

unsigned int
prv_world_get_gl_query_draw_widgets(te_world* world) {
    return world->gl_query_draw_widgets;
}
#endif
