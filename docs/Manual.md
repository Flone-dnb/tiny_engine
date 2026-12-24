# Manual

This is a manual - a step-by-step guide to introduce you to various aspects of the engine. This manual will not explain every piece of code, only some high-level entities and their usage, more specific documentation can be always found in the source code comments.

# Creating a new game project

To create a new game project just clone the repository. There are already 2 game targets included with base game code see `src/game` and `src/game_lib`. After cloning just continue working in `game_lib` target (which is included by the `game` target where you can change the game name and contents of `main.c`). The engine uses a custom build system which is similar to cmake, you can learn more about it at `tools/tb`.

In case you would want to update engine to a newer version just merge changes from the engine repository.

# Thread safety

The engine is single threaded for simplicity and because retro hardware (which this engine targets) often had just 1 core / 1 thread. So the engine expects all functions to be executed in a single (main) thread. Only game resource loading (deserialization) can be asynchronous (so you can show a loading screen while loading game resources). Although the engine is single threaded in the `include/thread` you can find cross platform thread and mutex functionality that you can use for various cases.

# Memory leak checks

In debug builds the engine has memory leak checks enabled (ASAN+CRT library on Windows and ASAN on Linux). Look for the output/debugger output tab of your IDE after running your project. If any leaks occurred it should print about them. You can test whether the memory leak checks are enabled or not by doing something like this:
```C
malloc(1);
// not using `free`
```
run your program that has this code and after your program is finished you should see a message about the memory leak in the output/debugger output tab of your IDE.

On Windows to log ASAN output to a file use `set ASAN_OPTIONS=log_path=asan.txt` before running the application from the command line.

# Naming

Engine types have the `te_` prefix (tiny engine). Functions have filename prefix so for example if you include `renderer.h` all of its functions will start with the `renderer_` prefix.

# Core objects

When the game is running the object ownership structure looks like this:

- `te_window` (i.e. game window) owns:
    - `te_game_manager` which manages core engine systems like:
        - `te_renderer`
        - `te_world` owns game entities, you can think of this as a game level
            - your game objects are here
        - etc.

This means that for example when you query `te_window` pointer in some of your game objects you should not free/destroy received pointer, that pointer will be valid during the whole lifetime of your game object.

# Managing pointers

When working with the engine you would often see the following approach: in order to create some engine object use `..._create()` function and later `..._destroy()` to destroy it. For example in order to create a camera (game object):

```C
#include "game/camera.h"

te_camera* camera = camera_create();
// later ...
camera_destroy(camera);
```

When the engine returns a pointer to you (like in the example above) often you need to make sure to free/destroy the pointer but in some cases you should not do that for example when the engine returns pointer to the game's window, in these cases the documentation for the function will specifically state that you should not free/destroy returned pointer so make sure to read the docs on the functions you are using.

# Config files

`te_config` provides functionality for reading and writing config files, these are human-readable text files in a custom format which is similar to INI or TOML but way simpler (see `config.h` for more info).

You can use `te_config` for creating game save files and various config files. Game levels (worlds) are also saved using `te_config` and are also stored in this human-readable format. There's no special file extension for such config files and it does not matter which you use, you can use the ".txt" extension for example. Note that it might be not a good idea to use ".ini" or ".toml" extensions because `te_config` format might not be compatible to INI or TOML (see `config.h` for details), although there still might be good reasons to use such file extensions anyway (for example for text editors to apply syntax highlighting), it's up to you to decide.

# Game world

Create a new game world (level) using the following code:

```C
te_world* game_world = game_manager_create_world(game_manager, "game");

// ... and later don't forget to:
game_manager_destroy_world(game_manager, game_world);
```

Game world is a container for game objects (game object are described in the next section).

In order to save the world use `world_save_to_file` and in order to add game objects from a file to a world use `world_add_from_file`. Using these functions you can implement sublevels and prefabs (sort of): create a small scene in the editor (or in the code) then save it, then add this world (sublevel) to some other world (main level) using the "add from file" function.

If you only need to load a single game object from a file (for example a model) you can use `model_create_from_file` and for any custom game objects you can implement a similar function.

# Game objects

You can find all available game objects in `src/engine_lib/include/game`.

The camera is a game object that's needed to view the world, here's an example of creating such object:

```C
te_camera* camera = camera_create();
world_spawn_game_object(game_world, camera, camera_get_game_object_info()); // spawn first
world_set_active_camera(game_world, camera); // then set active
```

After you spawn some game object in the world the world takes the ownership of the object and becames responsible for despawning and destroying that object so you don't have to manually despawn/destroy spawned game objects. In case you need to manually manage some game object's lifetime you need to explicitly despawn a game object then it's your responsibility to destroy the object.

Other game objects include things like models (meshes, optionally with a skeleton), their usage is similar.

# Lighting

The lighting is very simple in this engine, all lighting parameters are stored in `te_light_params` which you can query and modify using the function `renderer_get_light_params`, returned object has parameters like ambient light, distance fog color, directional light color/direction and etc.

# Import GLTF

The editor provides a button to import GLTF/GLB files (`import.h` is used). Imported GLTF scene will appear in a new directory as a new world file. You can then load this GLTF scene by creating a new world and using the `world_add_from_file` function or you can add this imported GLTF scene to your already existing game world by using the same `world_add_from_file` function.

# Sound

To play a sound first create a sound object:

```C
#include <sound_manager.h>

te_sound_manager* sound_manager = game_manager_get_sound_manager(game_manager);
te_sound* sound = sound_create(sound_manager, "game/sound.mp3"); // located at "res/game/sound.mp3"
```

Then you can configure it using the `sound_...` functions.

To play the sound you have multiple options, you can manually manage the sound's lifetime and have full control over the sound, for that just use the sound's functionality (like `sound_play`, `sound_stop` and etc.).

Otherwise you can transfer the ownership of the sound to a world like so:

```C
// autoplays the sound and later destroys it:
world_play_fire_and_forget_sound_2d(world, sound);
// or
world_play_fire_and_forget_sound_3d(world, sound, world_pos);
```

or to a model like so:

```C
// attaches the sound but does not autoplay
model_attach_sound(model, sound);
```

In this case of a world when the sound is finished or stopped (or when the world is destroyed) the sound will also stop and will be automatically destroyed. In the case of a model the sound is destroyed when the model is destroyed.

# Debug tools

Debug tools include things like `debug_drawer` (for rendering debug text and shapes) and `debug_console` (for registering new dev cheat commands and performance stats). In order to show/hide `debug_console` press the tilde (~) button on your keyboard.

Debug console can show various statistics such as FPS, RAM usage, number of drawn meshes, various GPU metrics and etc. In order to show/hide such statistics use the commands `show_stats` and `hide_stats` (or `show_fps` and `hide_fps` for only FPS). Note that with `show_stats` you might want to also use the command `set_fps_limit 0` and `set_enable_vsync 0` to make sure your GPU is running at max power (not being limited).

To view debug stats using a gamepad you can click both the "start" button and the "menu" button (sometimes called the "back" button) to both toggle debug stats command and disable fps limit while the stats are visible.

Debug tools are disabled in the "Release" build mode but if you need them in your release builds you can enable them if you specify `tb game release ENGINE_FORCE_ENABLE_DEBUG_TOOLS`, the build system will then print a warning that you enabled debug tools in release build.

Note that in case you created a custom game object and want it to (for example) draw something when used in the editor you can use `ifdef ENGINE_EDITOR` macro for code that will only run in the editor.

# Texture import

There's no texture import, just copy your image somewhere inside of the `res` directory.

In order to use the imported texture (for example on a model) you need to assign it using the editor or using the code like so:

```C
model_set_texture(model, "game/texture/sometex.png"); // located at `res/game/...`
```

When you import a GLTF/GLB file textures will be automatically imported (copied) to the `res` directory and the connection between imported meshes and their assigned textures will be saved in the imported files.

# Loading a custom font

By default there's a default font `font_bitmap.bin` in the `res/engine` directory. In order to load a custom font you need to have a .ttf file to load (there is a default .ttf in the tools/convert_ttf/font). To load the font file you need to convert it to engine's internal format, compile `convert_ttf` tool and run it. It operates on the files from the `tools/convert_ttf/font` directory: it will take specific characters (specified in `chars_to_load.txt`) from the `font.ttf` file and create `font_bitmap.bin` next to the `font.ttf` file. Copy the resulting `font_bitmap.bin` to `res/engine` and replace the default one.

If you have big text in your game and the text looks a little blurry you can increase the font quality by modifying the `FONT_HEIGHT_PIX_TO_LOAD` macro in the `main.c` of `convert_ttf` but note that bigger font means bigger bitmap file.

Note that if in `chars_to_load.txt` you have non-ASCII characters make sure the file is saved in the UTF-8 encoding.

# Widgets

UI elements are called widgets, you can find them in the `src/engine_lib/include/widgets` directory.

All widgets contain a `te_widget` object inside of them, it implement base widget functionality such as: position, size, being able to attach to other widgets (thus creating a widget hierarchy) and so on. You can get `te_widget*` by using `..._get_widget` function on your widget.

In order to display a widget (and all of its attached child widgets) you need to spawn the root widget in a world (same as with regular game objects). You can also spawn widget by attaching a non-spawned widget to a spawned widget using the `set_parent` function.

# Type reflection

`type_database.h` is used for registering a type info, you need to define a unique string (ID) of your type and then register it in the type database, here's a short example from `te_model`:

```C
void model_get_type_id(void) {
    return "model";
}

void model_register_type(void) {
    te_type_info* info = type_info_create(model_get_type_id());
    type_info_add_vec3_variable(info, "position", model_set_position, model_get_position);
    type_info_add_string_variable(info, "texture", model_set_texture, model_get_texture);
    type_info_add_vec2_variable(info, "texture_tiling", model_set_texture_tiling, model_get_texture_tiling);

    type_database_register_type(info);
}
```

Later in order to get type info all you need is this "type ID" string and a `void*` pointer to an object:

```C
const te_type_info* info = type_database_get_type_info(some_id);
if (info == NULL) {
    TODO; // not registered
}

// use setters/getters from `info`
```

# Tick callbacks

`te_game_manager` provides a way to register tick callbacks (called every frame):

```C
unsigned int id = game_manager_add_tick_callback(game_manager, my_obj, my_callback);

// ... later:
game_manager_remove_tick_callback(game_manager, id);
```

# Creating a custom game object and a renderer

In case your game needs more custom functionality you can modify the engine code for your game specifically. Use `te_particle_emitter` and `te_particle_renderer` as a reference, they are small and fairly easy to replicate.


