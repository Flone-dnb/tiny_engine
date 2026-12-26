#include <ui/viewport_overlay.h>

#include <stdlib.h>
#include <snprintf.h>
#include <widget/widget.h>
#include <widget/text_widget.h>
#include <widget/button_widget.h>
#include <world.h>
#include <misc/wchar_funcs.h>
#include <game_manager.h>
#include <render/renderer.h>
#include <window.h>
#include <io/log.h>
#include <render/debug_drawer.h>
#include <misc/memory_usage.h>
#include <bsp.h>
#include <ui/editor_theme.h>

#define VO_OVERLAY_PADDING 0.01f

#define VO_SHORTCUTS_X_POS 0.01f
#define VO_SHORTCUTS_Y_POS 0.075f

#define VO_TOGGLE_COLLISION_X_POS 0.9f
#define VO_TOGGLE_COLLISION_Y_POS 0.015f

struct te_viewport_overlay {
    /* always valid, do not free/destroy */
    te_world* game_world;

    /* always valid, do not free/destroy - part of the game world (destroyed on world destruction) */
    te_text_widget* stats_widget;
    te_text_widget* shortcuts_widget;
    te_button_widget* button_toggle_collision;

    /* time (in seconds) since @ref stats_widget was updated */
    float time_since_stats_update_sec;
};

static void on_button_toggle_collision(te_button_widget* button);

te_viewport_overlay*
viewport_overlay_create(te_world* game_world) {
    te_viewport_overlay* vo = malloc(sizeof(te_viewport_overlay));

    vo->game_world = game_world;
    vo->time_since_stats_update_sec = 10.0f; /* to 100% update on first tick */

    /* prepare and spawn stats widget */
    {
        wchar_t* stats_text;
        unsigned int text_len;
        te_vec2 tmp2;

        vo->stats_widget = text_widget_create();
        {
            te_widget* widget = text_widget_get_widget(vo->stats_widget);

            vec2_set(VO_OVERLAY_PADDING, VO_OVERLAY_PADDING, tmp2);
            widget_set_relative_position(widget, tmp2);

            vec2_set(0.5f, 0.2f, tmp2);
            widget_set_relative_size(widget, tmp2);

            widget_set_is_serialization_allowed(widget, false);
        }

        text_widget_set_is_multiline(vo->stats_widget, true);
        text_widget_set_text_height(vo->stats_widget, 0.025f);

        stats_text = wchar_from_char("", &text_len);
        text_widget_set_text_own(vo->stats_widget, stats_text, text_len);

        world_spawn_widget(vo->game_world, text_widget_get_widget(vo->stats_widget));
    }

    /* prepare and spawn shortcuts widget */
    {
        wchar_t* shortcuts_text;
        unsigned int text_len;
        te_vec2 tmp2;

        vo->shortcuts_widget = text_widget_create();
        {
            te_widget* widget = text_widget_get_widget(vo->shortcuts_widget);

            vec2_set(VO_SHORTCUTS_X_POS, VO_SHORTCUTS_Y_POS, tmp2);
            widget_set_relative_position(widget, tmp2);

            vec2_set(0.5f, 0.2f, tmp2);
            widget_set_relative_size(widget, tmp2);

            widget_set_is_serialization_allowed(widget, false);
        }

        text_widget_set_is_multiline(vo->shortcuts_widget, true);
        text_widget_set_text_height(vo->shortcuts_widget, 0.018f);

        shortcuts_text = wchar_from_char(
            "Ctrl+N - new world\nCtrl+S - save world\nCtrl+Shift+S - save world as\nTab - "
            "toggle fullscreen",
            &text_len);
        text_widget_set_text_own(vo->shortcuts_widget, shortcuts_text, text_len);

        world_spawn_widget(vo->game_world, text_widget_get_widget(vo->shortcuts_widget));
    }

    /* prepare toggle collision button */
    {
        te_text_widget* text_widget;
        wchar_t* wtext;
        te_vec4 color;
        te_vec2 tmp2;
        unsigned int text_len;
        const float hpadding = 0.04f;
        const float width = 1.0f - VO_TOGGLE_COLLISION_X_POS - 0.006f;

        vo->button_toggle_collision = button_widget_create();
        {
            te_widget* widget = button_widget_get_widget(vo->button_toggle_collision);

            vec2_set(VO_TOGGLE_COLLISION_X_POS, VO_TOGGLE_COLLISION_Y_POS, tmp2);
            widget_set_relative_position(widget, tmp2);

            vec2_set(width, editor_theme_get_button_height(), tmp2);
            widget_set_relative_size(widget, tmp2);

            widget_set_is_serialization_allowed(widget, false);
            widget_set_custom_ptr(widget, vo);
        }

        editor_theme_get_button_color(color);
        button_widget_set_color(vo->button_toggle_collision, color);

        editor_theme_get_button_color_hovered(color);
        button_widget_set_color_hovered(vo->button_toggle_collision, color);

        editor_theme_get_button_color_pressed(color);
        button_widget_set_color_pressed(vo->button_toggle_collision, color);

        button_widget_set_on_clicked(vo->button_toggle_collision, on_button_toggle_collision);

        /* button text */
        text_widget = text_widget_create();
        {
            te_widget* widget = text_widget_get_widget(text_widget);
            widget_set_parent(widget, button_widget_get_widget(vo->button_toggle_collision));

            vec2_set(hpadding, 0.0f, tmp2);
            widget_set_relative_position(widget, tmp2);

            vec2_set(1.0f - hpadding, 1.0f, tmp2);
            widget_set_relative_size(widget, tmp2);
        }
        text_widget_set_text_height(text_widget, editor_theme_get_text_height());

        wtext = wchar_from_char("show/hide collision", &text_len);
        text_widget_set_text_own(text_widget, wtext, text_len);

        world_spawn_widget(
            vo->game_world, button_widget_get_widget(vo->button_toggle_collision));
    }

    return vo;
}

void
viewport_overlay_destroy(te_viewport_overlay* vo) {
    free(vo);
}

void
viewport_overlay_set_visibility(te_viewport_overlay* vo, bool is_visible) {
    te_widget* widget;
    te_vec2 tmp2;

    if (is_visible) {
        /* show stats */
        widget = text_widget_get_widget(vo->stats_widget);
        vec2_set(VO_OVERLAY_PADDING, VO_OVERLAY_PADDING, tmp2);
        widget_set_relative_position(widget, tmp2);

        /* show shortcuts */
        widget = text_widget_get_widget(vo->shortcuts_widget);
        vec2_set(VO_SHORTCUTS_X_POS, VO_SHORTCUTS_Y_POS, tmp2);
        widget_set_relative_position(widget, tmp2);

        /* show toggle collision */
        widget = button_widget_get_widget(vo->button_toggle_collision);
        vec2_set(VO_TOGGLE_COLLISION_X_POS, VO_TOGGLE_COLLISION_Y_POS, tmp2);
        widget_set_relative_position(widget, tmp2);
    } else {
        /* hide stats */
        widget = text_widget_get_widget(vo->stats_widget);
        vec2_set(1.0f, 1.0f, tmp2);
        widget_set_relative_position(widget, tmp2);

        /* hide shortcuts */
        widget = text_widget_get_widget(vo->shortcuts_widget);
        vec2_set(1.0f, 1.0f, tmp2);
        widget_set_relative_position(widget, tmp2);

        /* hide toggle collision */
        widget = button_widget_get_widget(vo->button_toggle_collision);
        vec2_set(1.0f, 1.0f, tmp2);
        widget_set_relative_position(widget, tmp2);
    }
}

void
viewport_overlay_tick(te_viewport_overlay* vo, float delta_time_sec) {
    /* update stats */
    vo->time_since_stats_update_sec += delta_time_sec;
    if (vo->time_since_stats_update_sec >= 2.0f) {
        char* src_text;
        wchar_t* stats_text;
        unsigned int text_len;
        int len;

        te_renderer* renderer =
            game_manager_get_renderer(world_get_game_manager(vo->game_world));
        const unsigned int vsync_enabled =
            window_is_vsync_enabled(renderer_get_window(renderer));
        const unsigned int fps = renderer_get_fps(renderer);
        const unsigned int fps_limit = renderer_get_fps_limit(renderer);

        const unsigned int process_mem =
            (unsigned int)(memory_usage_get_process_used_memory() / 1024 / 1024);
        const unsigned int total_used_mem =
            (unsigned int)(memory_usage_get_total_used_memory() / 1024 / 1024);
        const unsigned int total_mem =
            (unsigned int)(memory_usage_get_total_memory() / 1024 / 1024);

        const char* fmt = "FPS: %u (limit: %u, vsync: %u)\nRAM used (MB): %u (%u/%u)";
#if defined(ENGINE_ASAN_ENABLED)
        fmt = "FPS: %u (limit: %u, vsync: %u)\nRAM used (MB): %u (%u/%u) (ASan enabled)";
#endif

        vo->time_since_stats_update_sec = 0.0f;

        len = snprintf(
            NULL, 0, fmt, fps, fps_limit, vsync_enabled, process_mem, total_used_mem,
            total_mem);
        if (len < 0) {
            log_error(__FILE__, __LINE__, "snprintf error");
            abort();
        }
        src_text = malloc(sizeof(char) * (size_t)(len + 1));
        snprintf(
            src_text, (size_t)len + 1, fmt, fps, fps_limit, vsync_enabled, process_mem,
            total_used_mem, total_mem);

        stats_text = wchar_from_char(src_text, &text_len);
        text_widget_set_text_own(vo->stats_widget, stats_text, text_len);

        free(src_text);
    }
}

static void
on_button_toggle_collision(te_button_widget* button) {
    te_viewport_overlay* vo = widget_get_custom_ptr(button_widget_get_widget(button));
    (void)vo;
    /* TODO */
}
