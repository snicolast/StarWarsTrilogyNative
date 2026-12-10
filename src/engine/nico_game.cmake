# Star Wars Trilogy's side for NicoEngine (docs/NICOENGINE.md): what the
# engine compiles of this game, read by the engine's
# cmake/nico_game_module.cmake for the game's module (the end of
# CMakeLists.txt, nico_swt). The game's own build never reads it, and nothing
# in this folder is needed to build or play the game.

# The version of the engine's game API this side keeps (NICO_GAME_API_VERSION
# in the engine's api/nico_game_api.h). From 2 on the game gives its table
# (live_game.cpp, nico_game_entry) and the engine's host calls it; 6 gives
# the frames through the table (live_game.cpp gives the engine's adapter's:
# model3_tables.h), which lets the game be a module of its own; 7 the lever
# module, which the engine runs and whose state it gives the game; 8 the
# renderer's own rules for a surface (the Death Star's) and the dark the
# trench fades into ahead (its builder's depth_fade, read by the adapter); 9
# space: the world in space and the star field (its builder's space, stars
# and star_axes, read by the adapter), which the engine draws anew; 10 the
# explosions drawn anew (particles of fire) while the player has them on; 11
# the light of what glows (its builder's glows, read by the adapter), and
# Vader's glossy black and Tatooine's sand (game_scene.h, traits); 12 its HUD
# out to the sides, the shield lower (hud_sides.h); 13 Hoth's open sky in the
# place of its dome (game_scene.h, open_sky), the cracks filled, and the
# night sky and the sun's shafts on from the start (live_game.cpp, extras);
# 14 surface relief, and the calibration of src/video/look.h (the occlusion
# by the size of its worlds, kept off its soldiers and walkers, the
# saturation it starts with)
set(NICO_GAME_API 14)
set(NICO_GAME_ID swt)
set(NICO_GAME_BOARD model3)

# The Model 3 adapter, which reads the game's frames: the engine always takes
# the scene builder and the 2D of src/video (r3d_scene, r3d_screen,
# r3d_world, tilegen, sky_pack, image_io); these are this game's own besides
# (from src/video): the explosions its builder draws, whose sounds they play
# (src/audio/explosion_sound.cpp), and its debugging switches
# (src/runtime/env_switches.cpp); and what the builder reads for DOGFIGHT
# (private branch): the models' catalogue and the cockpit's images
set(NICO_GAME_ADAPTER_SOURCES r3d_explosions.cpp ../audio/explosion_sound.cpp ../runtime/env_switches.cpp
    r3d_catalog.cpp native_images.cpp)

# The game running inside the engine: the cabinet's game alone, on the
# engine's Model 3 board and sound board (its kit: model3/board, model3/sound,
# docs/MODEL3_BOARD.md), as the game's own program runs on them
set(NICO_GAME_KIT board sound)
# and this game's own part of them from src/: its part of the board
# (runtime.cpp), its drive board, its music board and its sound's touches.
# The menus, the records, the telemetry and the guns' outputs of the PC
# edition are not compiled: live_host.cpp stands for them
set(NICO_GAME_LIVE_SOURCES
    runtime/runtime.cpp
    runtime/drive_board.cpp
    runtime/inputs.cpp
    runtime/game_flow.cpp
    runtime/aim_hooks.cpp
    audio/cabinet_sound.cpp
    audio/dsb2.cpp
    # DOGFIGHT (private branch): runtime.cpp runs its flight and its engines'
    # sound; never asked for inside the engine, but linked all the same
    dogfight/dogfight.cpp
    dogfight/dogfight_cockpit.cpp
    dogfight/dogfight_hud.cpp
    audio/engine_sound.cpp)
set(NICO_GAME_LIVE_C_SOURCES third_party/z80/z80.c)                # (C files from the repository's root)
set(NICO_GAME_LIVE_INCLUDE third_party/z80 third_party/minimp3)    # (folders from the repository's root)
set(NICO_GAME_MUSASHI third_party/musashi)   # the sound board's 68000

# This folder: what stands for the game's window inside the engine (compiled
# with the emulator) and the game's table (starting it, its controls, its
# settings) with the board's moments
set(NICO_GAME_HOST live_host.cpp)
set(NICO_GAME_START live_game.cpp)

# The engine's control modules it is played with (NICO_MODULE_* in the API,
# also said in the table): the lever (the engine's modules/lever.h), which
# the engine runs and whose state it gives the game
set(NICO_GAME_MODULES lever)
