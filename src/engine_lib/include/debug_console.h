#pragma once
#if defined(ENGINE_DEBUG_TOOLS)

#include <stdbool.h>
#include <input/keyboard_button.h>

/* can be displayed in the game using the tilde (~) button
 * allows for creating and executing custom commands during the game */
typedef struct te_debug_console te_debug_console;

struct te_game_manager;

/* structure of a registered command in the debug console */
typedef struct te_debug_console_command {
    /* unique name of the command */
    const char* name;

    /* only 1 of these callbacks is non-NULL depending on how much arguments the command requires */
    void (*no_args)(struct te_game_manager* game_manager);
    void (*arg_uint)(struct te_game_manager* game_manager, unsigned int arg);
} te_debug_console_command;

void debug_console_register_command(te_debug_console_command command);

/* function to programmatically toggle "show_stats" command */
void debug_console_show_stats(void);
void debug_console_hide_stats(void);
bool debug_console_is_stats_shown(void);

/* ------------------------------------------------------------------------------------------------
 *                                       PRIVATE API
 * ------------------------------------------------------------------------------------------------ */

/* must be called before game is started and after game is finished */
void prv_debug_console_init(struct te_game_manager* game_manager);
void prv_debug_console_deinit(void);

void prv_debug_console_show(void);
void prv_debug_console_hide(void);

bool prv_debug_console_is_shown(void);

void prv_debug_console_on_keyboard_input(
    struct te_game_manager* game_manager, enum te_keyboard_button button);
void prv_debug_console_on_keyboard_input_text(const char* text);

void prv_debug_console_draw(float delta_time_sec);

/* groups various statistics that can be displayed using the debug console's command "show_stats" */
typedef struct te_debug_stats {
    unsigned int fps;

    /* in MB */
    unsigned int process_mem;
    unsigned int total_mem;
    unsigned int total_used_mem;

    float cpu_time_tick_callbacks_ms;

    unsigned int bsp_node_count;
    unsigned int bsp_max_depth;
    unsigned int rendered_opaque_model_count;
    unsigned int rendered_transparent_model_count;
    unsigned int cpu_ahead_gpu_frame_count;
    unsigned int playing_sound_count;

    float cpu_time_frame_ms;
    float cpu_time_submit_models_ms;
    float cpu_time_submit_particles_ms;
    float cpu_time_submit_widgets_ms;
    float cpu_time_submit_debug_ms;
    float cpu_time_swap_ms;

    float gpu_time_frame_ms;
    float gpu_time_draw_models_ms;
    float gpu_time_draw_particles_ms;
    float gpu_time_draw_widgets_ms;
    float gpu_time_draw_debug_ms;
} te_debug_stats;

/* returns always valid pointer to update debug stats */
te_debug_stats* prv_debug_console_get_stats(void);

#else
/* dummy code to avoid compile error ISO C forbids an empty translation unit
 * (because we include this file without ifdefs a lot) */
typedef int debug_console_dummy_translation_unit_error_preventer;
#endif
