#include <debug_console.h>

#if defined(ENGINE_DEBUG_TOOLS)
#include <snprintf.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <render/renderer.h>
#include <window.h>
#include <game_manager.h>
#include <misc/num_hashtable.h>
#include <io/log.h>
#include <misc/memory_usage.h>
#include <render/debug_drawer.h>
#include <glad/gl.h>

/* groups debug console data */
struct te_debug_console {
    te_game_manager* game_manager;

    te_num_hashtable* commands;

    /* current user input, non-NULL because preallocated
     * actually valid char count is @ref input_valid_len
     * size of this array is @ref input_total_len */
    char* input;

    /* result of the user input, displayed if @ref message_sec_left is > 0 */
    const char* message;

    te_debug_stats stats;

    /* copy of @ref stats displayed for @ref time_sec_to_update_stats */
    te_debug_stats displayed_stats;

    te_vec2 screen_pos;

    /* time (in seconds) left to display @ref message */
    float message_sec_left;

    /* time (in seconds) until @ref displayed_stats is updated */
    float time_sec_to_update_stats;

    /* number of valid elements in @ref input */
    unsigned int input_valid_len;

    /* total len of the array @ref input (excluding the NULL terminated character) */
    unsigned int input_total_len;

    bool is_shown;

    /* for @ref stats, can be drawn even if the console is hidden */
    bool show_stats;
    bool show_fps;
};

/* static to allow using debug console easily from various places */
static te_debug_console console;

void
prv_debug_console_show_stats(struct te_game_manager* game_manager) {
    (void)game_manager;
    console.show_stats = true;
    console.displayed_stats = console.stats;
    console.time_sec_to_update_stats = 0.0f;
}

void
prv_debug_console_hide_stats(struct te_game_manager* game_manager) {
    (void)game_manager;
    console.show_stats = false;
}

void
prv_debug_console_show_fps(struct te_game_manager* game_manager) {
    (void)game_manager;
    console.show_fps = true;
    console.displayed_stats = console.stats;
    console.time_sec_to_update_stats = 0.0f;
}

void
prv_debug_console_hide_fps(struct te_game_manager* game_manager) {
    (void)game_manager;
    console.show_fps = false;
}

void
prv_debug_console_init(te_game_manager* game_manager) {
    console.game_manager = game_manager;

    console.commands = num_hashtable_create(64, sizeof(te_debug_console_command), NULL);

    console.input_total_len = 65;
    console.input = malloc(sizeof(char) * console.input_total_len);
    console.input_valid_len = 0;
    console.is_shown = false;
    console.show_stats = false;
    console.show_fps = false;
    console.message = NULL;
    console.message_sec_left = 0.0f;
    console.time_sec_to_update_stats = 0.0f;
    memset(&console.stats, 0, sizeof(te_debug_stats));
    memset(&console.displayed_stats, 0, sizeof(te_debug_stats));

    vec2_set(0.01f, 0.95f, console.screen_pos);

    {
        te_debug_console_command command = {0};
        command.name = "show_stats";
        command.no_args = prv_debug_console_show_stats;
        debug_console_register_command(command);
    }
    {
        te_debug_console_command command = {0};
        command.name = "hide_stats";
        command.no_args = prv_debug_console_hide_stats;
        debug_console_register_command(command);
    }

    {
        te_debug_console_command command = {0};
        command.name = "show_fps";
        command.no_args = prv_debug_console_show_fps;
        debug_console_register_command(command);
    }
    {
        te_debug_console_command command = {0};
        command.name = "hide_fps";
        command.no_args = prv_debug_console_hide_fps;
        debug_console_register_command(command);
    }
}

void
prv_debug_console_deinit(void) {
    num_hashtable_destroy(console.commands);
    console.commands = NULL;

    free(console.input);
    console.input = NULL;

    console.input_total_len = 0;
    console.input_valid_len = 0;
}

void
debug_console_register_command(te_debug_console_command command) {
    num_hashtable_insert(console.commands, calc_string_hash(command.name), &command);
}

void
debug_console_show_stats(void) {
    prv_debug_console_show_stats(console.game_manager);
}

void
debug_console_hide_stats(void) {
    prv_debug_console_hide_stats(console.game_manager);
}

bool
debug_console_is_stats_shown(void) {
    return console.show_stats;
}

void
prv_debug_console_show(void) {
    console.is_shown = true;
}

void
prv_debug_console_hide(void) {
    console.is_shown = false;
    console.input_valid_len = 0;
    console.message_sec_left = 0.0f;
}

bool
prv_debug_console_is_shown(void) {
    return console.is_shown;
}

void
prv_debug_console_on_keyboard_input(
    struct te_game_manager* game_manager, enum te_keyboard_button button) {
    if (button == TE_KB_BACKSPACE && console.input_valid_len > 0) {
        console.input_valid_len -= 1;
        console.input[console.input_valid_len] = 0;
        return;
    }

    if (button == TE_KB_ENTER && console.input_valid_len > 0) {
        te_debug_console_command* found_command;
        te_debug_console_command target_command;
        unsigned int arg_pos;
        unsigned int i;
        unsigned int command_len;
        bool found_arg;

        /* check if arguments are specified */
        arg_pos = 0;
        found_arg = false;
        for (i = 0; i < console.input_valid_len; i++) {
            if (console.input[i] == ' ') {
                found_arg = true;
                arg_pos = i;
                break;
            }
        }

        command_len = found_arg ? arg_pos : console.input_valid_len;

        target_command.name = malloc(sizeof(char) * (command_len + 1));
        memcpy((char*)target_command.name, console.input, sizeof(char) * command_len);
        ((char*)target_command.name)[command_len] = 0;

        found_command =
            num_hashtable_find(console.commands, calc_string_hash(target_command.name));
        if (found_command == NULL) {
            console.message = "command not found";
            console.message_sec_left = 1.0f;
        } else {
            if (found_command->arg_uint != NULL
                && (!found_arg || (arg_pos + 1) >= console.input_valid_len)) {
                console.message = "the command requires arguments";
                console.message_sec_left = 2.0f;
            } else if (found_command->arg_uint != NULL && found_arg) {
                unsigned int num = (unsigned int)strtoul(console.input + arg_pos, NULL, 10);
                found_command->arg_uint(game_manager, num);

                console.is_shown = false;
            } else {
                found_command->no_args(game_manager);

                console.is_shown = false;
            }
        }

        free((char*)target_command.name);

        console.input_valid_len = 0;
    }
}

void
prv_debug_console_on_keyboard_input_text(const char* text) {
    const unsigned int text_len = (unsigned int)strlen(text);
    if (console.input_valid_len + text_len > console.input_total_len) {
        char* new_input;

        console.input_total_len = console.input_valid_len + text_len + 64;

        new_input = malloc(sizeof(char) * (console.input_total_len + 1));
        memcpy(new_input, console.input, sizeof(char) * console.input_valid_len);

        free(console.input);
        console.input = new_input;
    }

    memcpy(console.input + console.input_valid_len, text, text_len);
    console.input_valid_len += text_len;
    console.input[console.input_valid_len] = 0;
}

void
prv_debug_console_draw_stat(te_vec2 screen_pos, const char* fmt, ...) {
    va_list args;
    va_list args_copy;
    te_vec4 rgba;
    char* text;
    int len;

    va_start(args, fmt);
    va_start(args_copy, fmt);

    len = vsnprintf(NULL, 0, fmt, args);
    if (len <= 0) {
        log_error(__FILE__, __LINE__, "snprintf error");
        abort();
    }

    text = malloc(sizeof(char) * ((unsigned int)len + 1));
    vsnprintf(text, (unsigned int)len + 1, fmt, args_copy);

    vec4_set(1.0f, 1.0f, 1.0f, 1.0f, rgba);
    debug_drawer_draw_text_color_pos(text, console.time_sec_to_update_stats, rgba, screen_pos);

    screen_pos[1] += debug_drawer_get_default_text_height();

    free(text);
    va_end(args);
    va_end(args_copy);
}

void
prv_debug_console_draw(float delta_time_sec) {
    te_vec4 rgba;
    bool update_stats;

    vec4_set(1.0f, 1.0f, 1.0f, 1.0f, rgba);

    console.time_sec_to_update_stats -= delta_time_sec;

    update_stats = console.time_sec_to_update_stats <= 0.0f;
    if (update_stats) {
        te_debug_stats* stats;

        console.displayed_stats = console.stats;
        console.time_sec_to_update_stats = 2.0f;

        stats = &console.displayed_stats;
        stats->process_mem =
            (unsigned int)(memory_usage_get_process_used_memory() / 1024 / 1024);
        stats->total_used_mem =
            (unsigned int)(memory_usage_get_total_used_memory() / 1024 / 1024);
        stats->total_mem = (unsigned int)(memory_usage_get_total_memory() / 1024 / 1024);
    }

    if ((console.show_stats || console.show_fps) && update_stats) {
        te_renderer* renderer;
        te_debug_stats* stats = &console.displayed_stats;
        te_vec2 screen_pos;
        unsigned int fps_limit;
        unsigned int vsync_enabled;

        vec2_set(0.01f, 0.3f, screen_pos);

        renderer = game_manager_get_renderer(console.game_manager);

        vsync_enabled = (unsigned int)window_is_vsync_enabled(renderer_get_window(renderer));

        /* FPS */
        fps_limit = renderer_get_fps_limit(renderer);
        if (console.show_fps) {
            prv_debug_console_draw_stat(screen_pos, "FPS: %u", stats->fps);
        } else {
            prv_debug_console_draw_stat(
                screen_pos, "FPS: %u (limit: %u, vsync: %u)", stats->fps, fps_limit,
                vsync_enabled);
        }

        if (console.show_stats) {
            /* RAM */
            const char* ram_fmt = "RAM used (MB): %u (%u/%u)";
#if defined(ENGINE_ASAN_ENABLED)
            ram_fmt = "RAM used (MB): %u (%u/%u) (ASan enabled)";
#endif
            prv_debug_console_draw_stat(
                screen_pos, ram_fmt, stats->process_mem, stats->total_used_mem,
                stats->total_mem);

            prv_debug_console_draw_stat(
                screen_pos, "tick callbacks: %u",
                game_manager_get_tick_callback_count(console.game_manager));
            prv_debug_console_draw_stat(
                screen_pos, "%s: %.2f", "CPU time on tick callbacks (ms)",
                stats->cpu_time_tick_callbacks_ms);

            prv_debug_console_draw_stat(
                screen_pos, "%s: %u", "BSP node count", stats->bsp_node_count);
            prv_debug_console_draw_stat(
                screen_pos, "%s: %u", "BSP max depth", stats->bsp_max_depth);

            prv_debug_console_draw_stat(
                screen_pos, "%s: %u", "playing sounds",
                stats->playing_sound_count);

            /* rendered model count */
            prv_debug_console_draw_stat(
                screen_pos, "rendered opaque model count: %u",
                stats->rendered_opaque_model_count);
            prv_debug_console_draw_stat(
                screen_pos, "rendered transparent model count: %u",
                stats->rendered_transparent_model_count);

            /* CPU stats */
            prv_debug_console_draw_stat(
                screen_pos, "%s: %.2f", "CPU time to submit a frame (ms)",
                stats->cpu_time_frame_ms);
            prv_debug_console_draw_stat(
                screen_pos, "- %s: %.2f", "models", stats->cpu_time_submit_models_ms);
            prv_debug_console_draw_stat(
                screen_pos, "- %s: %.2f", "particles", stats->cpu_time_submit_particles_ms);
            prv_debug_console_draw_stat(
                screen_pos, "- %s: %.2f", "widgets", stats->cpu_time_submit_widgets_ms);
            prv_debug_console_draw_stat(
                screen_pos, "- %s: %.2f", "debug", stats->cpu_time_submit_debug_ms);
            prv_debug_console_draw_stat(
                screen_pos, "- %s: %.2f", "swap", stats->cpu_time_swap_ms);

            if (GLAD_GL_ARB_timer_query != 1 || GLAD_GL_ARB_occlusion_query != 1) {
                prv_debug_console_draw_stat(
                    screen_pos, "%s",
                    "GL_ARB_timer_query and/or GL_ARB_occlusion_query not supported");
            } else {
                /* GPU stats */
                prv_debug_console_draw_stat(
                    screen_pos, "CPU is ahead of the GPU on %u frame(s)",
                    stats->cpu_ahead_gpu_frame_count);
                prv_debug_console_draw_stat(
                    screen_pos, "%s: %.2f", "GPU time to draw a frame (ms)",
                    stats->gpu_time_frame_ms);
                prv_debug_console_draw_stat(
                    screen_pos, "- %s: %.2f", "models", stats->gpu_time_draw_models_ms);
                prv_debug_console_draw_stat(
                    screen_pos, "- %s: %.2f", "particles", stats->gpu_time_draw_particles_ms);
                prv_debug_console_draw_stat(
                    screen_pos, "- %s: %.2f", "widgets", stats->gpu_time_draw_widgets_ms);
                prv_debug_console_draw_stat(
                    screen_pos, "- %s: %.2f", "debug", stats->gpu_time_draw_debug_ms);
            }

            if (fps_limit > 0 || vsync_enabled) {
                prv_debug_console_draw_stat(
                    screen_pos, "%s", "! FPS LIMIT AND VSYNC AFFECTS STATS !");
            }
        }
    }

    if (!console.is_shown) {
        return;
    }

    if (console.message_sec_left > 0.0f) {
        console.message_sec_left -= delta_time_sec;
        debug_drawer_draw_text_color_pos(console.message, 0.0f, rgba, console.screen_pos);
        return;
    }

    if (console.input_valid_len == 0) {
        debug_drawer_draw_text_color_pos("type a command...", 0.0f, rgba, console.screen_pos);
    } else {
        debug_drawer_draw_text_color_pos(console.input, 0.0f, rgba, console.screen_pos);
    }
}

te_debug_stats*
prv_debug_console_get_stats(void) {
    return &console.stats;
}

#endif
