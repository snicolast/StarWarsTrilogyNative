# Star Wars Trilogy in NicoEngine

[NicoEngine](https://github.com/snicolast/NicoEngine) is the engine the Nico
recompilations share. It runs this game inside its own program, with its
editor and options, from a module this game's build makes:
`build/nico_swt.dll`, with the game's scene builder, its emulator and its
sound, the engine's Model 3 adapter and the game's own recompiled program
(`build/gen`, made from your ROM by this game's build). The engine opens this
folder as a project and loads that library. Nothing the engine does there
changes how the game plays by itself, and `StarWarsTrilogy.exe` is built the
same with or without it: the game still draws with its own renderer, which
shares part of the engine's code ([phase 5](#the-renderers-code-shared-with-the-engine-phase-5)).

The engine asks every game for the same things, through its **game API**
(the engine's `docs/GAME_API.md` and `api/nico_game_api.h`). This file says
what this game gives, where it is, and what in the game must not be deleted
or renamed although the game itself may not use it.

**API version kept: 14** (`src/engine/nico_game.cmake`, `NICO_GAME_API`).

## The game's side: `src/engine/`

Compiled into the game's module for the engine (`nico_swt`, below);
`StarWarsTrilogy.exe` never has it.

| File | What it is |
| --- | --- |
| `nico_game.cmake` | What goes into the engine's side of the game: the API version, the game's id, the adapter's own files, the emulator's files, the Z80 and the 68000 cores, the control modules. The engine's `cmake/nico_game_module.cmake` reads it. |
| `game_scene.h` | The game as the engine's Model 3 adapter sees it: identity, the builder's setup (the game's own explosions, no duel or stage until the running game says it), the viewports that follow the world's camera and the star field, the material traits, the renderer's extras on from the start. |
| `live_game.h`, `live_game.cpp` | The game running in the engine. `live_game.cpp` gives the game's table (`nico_game_entry`, plain C, the module's one export): starting the boards as `app.cpp` does for the cabinet's game, holding it, its controls, its settings, stopping it, and its frames, made by the engine's adapter (`new_source`, `new_live_frames`: the engine's `model3/model3_tables.h`). `live_game.h` has what is still C++: the board's moments around each frame's build (the picture's width, the duel and the stage told to the builder), the skies, the objects, the report. |
| `live_host.cpp` | What the emulator asks of whoever hosts it, stood in for: the records, the frame log, the telemetry and the guns' outputs are never on inside the engine. What the game is at (a duel turns the lever round, the stage) is read at each vblank as the game's own `stats_frame` does. |

Inside the engine the game is the cabinet's: a coin and START, attract mode,
no menu of the PC edition, nothing written to `save/` but the cabinet's
EEPROM (kept apart from the game's own).

## Testing a phase

Open the SWT project in NicoEngine. Before the first F5, press **F1** and
choose **Debug > Start at > Yavin 3 (trench)**. Close the menu and press
**F5**. The board runs through the earlier phases at full speed with sound
muted, using the same phase jump as the standalone DEBUG menu. The engine
saves the selection. Pick **Cabinet** to restore normal startup. Once the
game has started, F5 resumes it. Restart NicoEngine to use a new selection.

For one launch without saving the selection, run this in the engine folder
with the path to your SWT project.

```bat
NicoEngine.exe "C:\Games\StarWarsTrilogyNative" --play --set swt_phase=3
```

The values are 0 for the cabinet, 1–3 for Yavin, 4–6 for Hoth, 7–9 for
Endor, 10–12 for the second space stage and 13–14 for the duels.
`SWT_DEBUG_MENU` controls the standalone menu only.

## Motion Smooth

The standalone game and the module use the pinned engine's
`model3/motion/vertex_motion.h` for rigid scenery and ordinary vertex pairs.
SWT supplies contiguous polygon corners and counts only visible movement.
It still tracks the camera, identifies rigid VROM nodes, pairs repeated
models across viewports and handles native scenes. The standalone build
reads `model3/kit.cmake`. The module requests `motion` in
`src/engine/nico_game.cmake`. Both keep SWT's scene builder.

### Triangle history and linking (on by default)

Both builds use NicoEngine `2064332` (#238). `VertexMotion::link_vertices`
indexes each complete triangle and links its three corners together when
the previous frame also has a triangle index. The kit validates the keys
and falls back to individual lookups for irregular input. Visible and
hidden faces share a single history.

SWT opts into fast linking in both builds. Each corner gets its previous
position in one write. Fully rigid scenery skips the history lookup,
but still saves its current positions for the next frame. Set
`NICO_R3D_FAST_LINKS=0` to keep triangle batching with the original linker.

Set `NICO_R3D_LINK_TRIPLES=0` to keep the triangle index but process each
corner individually. `NICO_R3D_MOTION_TRIANGLES=0` restores SWT's previous
`link_polygons` path, including the joined key buffer. Each builder reads
all three switches once. Clear them or set them to `1` to restore the defaults.

### VROM mesh cache (on by default)

Both builds compile `model3/scene/r3d_mesh.cpp`. Each builder caches decoded
VROM geometry until the ROM binding changes. Placement, colour, textures,
culling and motion keys are resolved for each draw. The last polygon still
supplies corners to the next model. Polygon RAM, models borrowing corners
from a previous model and Echo Base lists with wall or cable corrections
are decoded live. The standalone game rejects hidden one-sided faces before
transforming the remaining corners. The module keeps them for motion.

Clear `NICO_R3D_MESH` for silent replay. Set it to `off` to decode live,
`check` to compare live geometry with cached polygons, or `replay` to log
cache use during replay. The `scene_mesh_motion` test compares visible
and hidden vertices across all three paths and checks cache invalidation.

### Compact world history (on by default)

Both builds use the kit's reusable `FrameTable` storage in SWT's own world
tracker. Set `NICO_R3D_WORLD_COMPACT=0` before starting the game or the
host to restore the original maps. Each tracker reads the setting once.
An unset or empty value and `1` select compact history. Other values use
the original maps. Copy pairing and direct output are independent.

The tracker still estimates camera motion from both instance paths and
model occurrences. Compact mode keeps the 120-frame appearance history
only when `SWT_APPEAR_FADE` is set. The trench depth fade is separate.
The `scene_world` and `scene_world_fade` tests compare the two modes
across path changes, repeated models, an empty frame and a restart.

### Fast copy pairing (on by default)

Both builds use the engine's `model3/motion/copy_pairing.h` to match copies
on the same path. They use bounded matching, reusable frame tables and the
engine's run-based remapper by default. Set `NICO_R3D_PAIR_COPIES=0` before
starting the game or the host for reference storage and SWT's original
remap loop. Each builder reads the setting once. An unset or empty value
and `1` select fast pairing. Other values select the reference path.

In both modes SWT then recovers scenery that changes viewport on Hoth.
Only VROM models qualify. Polygon RAM can hold a different object on the
next frame (#80). SWT applies the completed map once to each stream of
visible and hidden corner keys, then saves the corrected instances for the next
frame. An empty frame clears the history. The `scene_copy_pairing` test
covers both modes with and without hidden faces.

### Direct opaque output (on by default)

Both the standalone game and the NicoEngine module use direct output
by default through `model3/scene/viewport_pass.h`. Set
`NICO_R3D_DIRECT_EMIT=0` before starting the game or the host to restore
staged output. Unset it or set it to `1` to use direct output again.
An empty value uses the default. Other nonempty values select staged
output. Each builder reads the setting once at construction.

In direct mode the walker writes opaque vertices and their keys into
the final buffers. Instance ranges are made relative to their viewport
before world tracking. Translucent faces still follow the opaque pass.
The module already writes hidden faces directly and their ranges stay
relative to the viewport's first hidden vertex. The model viewer keeps
staging so that centring its models cannot move an earlier viewport.

### Scene profiling (off by default)

SWT keeps its own builder (`NICO_GAME_KIT board sound motion`). Both the
executable and the module use NicoEngine's `SceneProfile` inside that
builder. Set `NICO_R3D_PROFILE` to a file prefix before starting the game
or host. The parent directory must exist. The first builder opens
`<prefix>.scene.csv` for writing, replacing an earlier file with that name.
Use a separate prefix for each run. For example, from PowerShell:

```powershell
$env:NICO_R3D_PROFILE = "swt-on"
.\StarWarsTrilogy.exe --no-menu
$env:NICO_R3D_PROFILE = "swt-off"
.\StarWarsTrilogy.exe --no-menu --no-interp
Remove-Item Env:NICO_R3D_PROFILE
```

Enable Motion Smooth in settings for the first run. Each row describes
one call to `build`, including synchronous calls with interpolation off.
Several images may use that scene. The standalone renderer does not write
the engine's `.render.csv`. Its existing `SWT_FRAMELOG` still records
preparation (`R`, asynchronous only) and presentation (`P`).

Use NicoEngine's `tools/model3/profile_report.py` on the scene files.
Choose matching 3D frame ranges with `--first` and `--last`. The walk
includes setup and model processing. `models_ns` is part of `walk_ns`.
Set `NICO_R3D_PROFILE_VERTICES=1` only for a separate diagnostic run.
It measures the remaining position transforms and vertex attributes after
SWT's first-corner visibility check. This adds a clock read at each end
of each block and the time is already included in `models_ns`.

In SWT, `hud_ns` covers the screen pass after sorting and letterbox
removal, including world lighting, glows, HUD and sky. There is no
separate texture pack stage. `pair_copies_ns` covers copy matching,
`rigid_ns` combines setup and observation, and `link_vertices_ns` covers
the active triangle or polygon path. Explosions and fixed native geometry
follow linking in `post_other_ns`. The old `R` field `pair` combines
several of these costs. CSV formatting and reuse analysis happen after
`build_ns` ends and still cost the caller time.

### Standalone GPU and presentation timing

With the same `NICO_R3D_PROFILE` prefix, the game window also writes three
files. Use a different prefix for every process and run. Read these files
after the process has stopped. The module uses its host's renderer instead.

- `.present.csv` records each window image submitted for presentation and
  the Vulkan result as an unsigned 32-bit value. A resize that prevents
  recording produces no row. Menu-only images have `rendered=0`. The
  interpolation fraction sent to the renderer is scaled by one million.
  CPU times separate the fence, acquire, recording and submit/present.
- `.gpu.csv` records the renderer's timestamp interval through composition,
  excluding subsequent UI commands. The next record resolves the previous
  image after its fence. The final sample is read on orderly shutdown.
  The engine's timestamp counter wrap handling and GPU pass boundaries
  apply. `gpu_world_ns` excludes AO. The five reported intervals cover
  part of `gpu_ns`. This works independently of `SWT_GPUTIME`.
  The same row reports bytes copied (`vertex_bytes`), bytes left in place
  (`reused_bytes`) and CPU time for the reuse check and any copy
  (`vertex_copy_ns`). These counters are available even if GPU timestamps
  are unavailable. They measure writes to mapped memory, not PCIe traffic.
- `.wait.csv` records the result and return time of presentation waits where
  supported. Startup waits can precede the first game image. Wait completion
  approximates display timing. It does not measure physical scanout.

Join the files using the process-local image number for GPU data and a
unique, nonzero Vulkan present ID for waits. One scene can be drawn many
times. The scene number and serial are consistency checks. For example:

```powershell
python tools/presentation_report.py --prefix swt-on --first 2600 --last 3199 --out yavin.csv
python tools/presentation_report.py --log frames.log --out legacy.csv
```

The second command also accepts the shared P/S layout of TLW's
`LW_FRAMELOG`. Legacy logs cannot identify individual GPU samples and
give no Vulkan result. The exporter leaves unavailable fields empty.
`gpu_valid=0` means an unsupported or unreadable query. A blank value
means there was no corresponding sample. In particular, `--frames`
can stop the process from the game thread with a query or wait pending.
Use a measurement window inside the capture. Never interpret missing
samples as zero elapsed time or a missed refresh.

### Widescreen fills (phase 4F)

When SWT widens a world or shared-world viewport, it checks the existing
98 % depth cutoff before projecting a triangle (SWT #210), so near
triangles are never projected just to be rejected. The shared-edge pass
still widens both halves of a quad together, and overlays keep their
full-screen and backdrop rules. Vertex buffers matched byte for byte on
4,701 states in Yavin, Hoth and Endor at 4:3, 16:9 and 21:9.

### Where SWT stands after the Motion Smooth block (19 December 2026)

The Motion Smooth optimization block closed with SWT #213 and update 45.
Both builds then used NicoEngine `81b7d37` with all Real3D optimizations
through phase 4 enabled, including fast links. SWT retained its own
scene builder and camera tracking.

Measured on the CPU, scene builder only, as each PR computed it from
unrounded data. None of these is a frame rate, and none is chained with
the engine's cumulative estimate for TLW and LAM:

| Change | What is timed | Yavin | Hoth | Endor |
| --- | --- | ---: | ---: | ---: |
| NicoEngine #225, fast links (SWT #209) | `link_vertices` only | -11.7 % | -5.7 % | -4.8 % |
| NicoEngine #229 (SWT #213) | full builder, mean of 4 medians | 5.909 to 5.787 ms (-2.06 %) | 0.962 to 0.921 ms (-4.20 %) | 0.944 to 0.904 ms (-4.23 %) |
| Phase 4F (SWT #210), 16:9 / 21:9 | `r3d_widen_screen_fills` only | -26.3 / -20.7 % | -59.6 / -60.7 % | -56.4 / -56.3 % |

Checks for #213: 29/29 tests; geometry, previous positions, movement counts
and view parameters matched on 1,567 recorded states; 60 RGB frame pairs
matched at 16:9 (interpolation 0.5 and 1.0, cinema effects off in Yavin);
all 1,567 scene states reached the renderer in automated 120 Hz runs.

What came after this block is the renderer's: phase 5, below.

## The renderer's code shared with the engine (phase 5)

`StarWarsTrilogy.exe` draws with its own renderer (`src/video`), and the
module with the engine's. Since 19 December 2026 the executable replaces
the infrastructure of its renderer with the engine's, one piece at a time.
The game pins NicoEngine `f151d6f`: `2064332` (#238) and nothing more than
SYNC TO MONITOR (`frame/monitor_sync.h` and the board's refreshes, #304 and
#305). Update 46 has all ten steps:

| Step | Shared from the engine | SWT | Engine |
| --- | --- | --- | --- |
| 5A | Vertex buffer reuse, `render/vertex_upload.h` | #216 | #231 |
| 5B | Start-up pipelines, `render/pipeline_build.h` | #217 | there already |
| 5C | Four shaders | #218 | there already |
| 5D | DLSS and DLAA, `render/dlss*` | #219 | #232 |
| 5E | Dynamic resolution, `render/dynamic_resolution.h` | #220 | #233 |
| 5F | Temporal sampling, `render/temporal_sampling.h` | #221 | #234 |
| 5G | Mapped buffers, `render/mapped_buffer.h` | #225 | #235 |
| 5H | Images and render targets, `render/real3d_targets.h` | #226 | #236 |
| 5I | Texture uploads, `render/texture_uploads.h` | #227 | #237 |
| 5J | Texture RAM rows, `render/texture_rows.h` | #228 | #238 |

Each step drew the same picture as the one before in Yavin, Hoth and Endor
(60 to 160 RGB pairs, pixel by pixel). The timings below cover one piece
each. None is a frame rate, and they are not to be added up.

Still the game's own: the world, ambient occlusion and composition shaders
(`src/video/shaders`), the ray tracing (`r3d_raytrace.*`), the atmosphere,
the 2D layers, the menu overlay's drawing (`ui_overlay.*`) and the window
with its Vulkan device (`vk_presenter.*`). The engine has its own version of
all of them, with this game's touches, and draws the module with it. Both
pictures are still to be compared before the executable can take the
engine's renderer whole, as The Lost World did (the engine's
`docs/SHARED_RENDERER.md`).

### Vertex buffer reuse (phase 5A)

The standalone renderer shares NicoEngine's `render/vertex_upload.h`.
The first image of each scene copies its vertices into the mapped buffer.
Further images can change the interpolation fraction without copying the
same vertices again. Each `set_scene` changes the serial, even if the game
repeats a frame number. A new buffer or an empty scene invalidates the
stored range. Texture uploads and the 2D layers still update independently.

Reuse is on by default in the standalone game. Set `NICO_R3D_REUSE_UPLOADS=0`
before launch to compare with a copy on every image. The editor host keeps
its own default (off).

In two runs per mode at 120 Hz (1365 x 768, RTX 5070 Ti, reversed order),
reuse avoided about 52% of mapped vertex bytes in each scene. Mean CPU
time per image for the check and copy fell from 0.437 to 0.207 ms in
Yavin, 0.063 to 0.030 ms in Hoth and 0.068 to 0.031 ms in Endor. These
timings cover the vertex copy alone, separate from scene construction.
All 60 RGB pairs matched the #229 reference at interpolation 0.5 and 1.0
with cinema effects off in Yavin.

### Startup pipeline creation (phase 5B)

The standalone renderer uses NicoEngine's `render/pipeline_build.h` to
create its 12 Vulkan graphics pipelines. Each job owns a different output
handle. Only the startup thread handles the window and progress display.
The renderer waits for all jobs before releasing shader modules and checks
every handle, including the sky glow pass. Shader code, cache keys and
the editor module are unchanged.

By default the engine uses up to four threads. Set
`NICO_PIPELINE_THREADS=1` to create the pipelines on the startup thread.
The Vulkan log reports elapsed time, worker count and whether the game
cache matched. `SWT_INIT_LOG=1` also identifies individual pipelines by
their position in the job list, independent of completion order.

Across four runs per configuration on Windows with an RTX 5070 Ti, the
median time from the first pipeline log entry to renderer readiness fell
from 7.4 to 4.2 ms with a matching game cache. With an empty game cache,
the medians were 105.1 and 43.1 ms. The driver can still reuse previous
work. These measurements describe pipeline preparation only. They do
not predict first-run compilation, total launch time or in-game FPS.

### Shared shaders (phase 5C)

The standalone build takes the full-screen triangle (`compose.vert`),
bloom filter (`bloom.frag`), light shafts (`rays.frag`) and menu overlay
(`ui.frag`) from NicoEngine's `render/shaders`. The game still compiles
them with its own glslang target and platform defines. The generated
header names and SPIR-V are unchanged from SWT #217 at engine `68318e2`.

The world, ambient occlusion and final composition shaders remain in
`src/video/shaders`. They depend on SWT's scene layout and material flags.
List new game shaders explicitly in CMake so old local copies left by
an update cannot override shared sources.

### Shared DLSS and DLAA (phase 5D)

The standalone game and `tools/dlss_bridge` resolve the same engine through
`cmake/nico_engine.cmake`. By default they use the archive and SHA-256 in
`third_party/deps.txt`. Pass `-DNICO_ENGINE_DIR=<checkout>` to both builds
to test a local engine. The headers require NicoEngine #232 or later so
the game can keep its own Vulkan presenter and window.

On Windows, launcher builds use the engine's `render/dlss_loader.cpp`.
MSVC builds with the NGX SDK can link `render/dlss.cpp` directly. The
standalone DLL target wraps the same implementation in SWT's
`src/video/dlss_bridge.cpp`. The existing NicoLauncher DLL still uses
ABI 4. Linux and SDK-free builds use the engine stub. macOS keeps its
own fallback. The game still chooses the rendering mode and supplies
the motion vectors.

Run `python tools/check_dlss_bridge.py` to check the launcher DLL's ABI.
The script reads the pinned engine header from a verified local ZIP or
from the corresponding GitHub commit. Set the environment variable
`NICO_ENGINE_DIR` to check a local checkout instead. When changing the
engine pin, review changes to `render/dlss.cpp` as well as the ABI.
For pixel comparisons, set `SWT_DYNRES_SCALE=1` and check the recorded
input dimensions. Adaptive resolution can vary even between runs of
the same executable.

### Shared dynamic resolution (phase 5E)

The standalone renderer uses NicoEngine's `render/dynamic_resolution.h`
for DLSS and DLAA. The controller chooses the size to draw within the
allocated input and adjusts the scale from GPU time. It respects the
minimum input accepted by NGX and derives height from the rounded width.

SWT still supplies the frame budget, checks the active motion pass and
reads the GPU timestamps. It chooses the current image size before
processing the previous GPU sample, so that sample affects the next
image. The engine viewer reads the sample before choosing the size.
Keep that order when comparing with SWT #219.

`SWT_NO_DYNRES=1` disables scaling. `SWT_DYNRES_SCALE=0.8` requests a
fixed share of the selected input size, subject to the DLSS minimum.
For example, at 1365 by 768 in Quality mode this draws 728 by 410 within
a 910 by 512 input. Check the width and height in the GPU profile when
comparing captures.

### Shared temporal sampling (phase 5F)

SWT uses NicoEngine's `render/temporal_sampling.h` to track the previous
interpolation point for motion vectors. Advance the sampler once per 3D
draw, including when Motion Smooth draws the same scene at a new time.
Presenting an already composed image leaves the sampler untouched.

The selected mode determines both the input size and the length of the
Halton sequence. DLAA uses 8 positions. DLSS Quality, Balanced, Performance
and Ultra Performance use 18, 24, 32 and 72 respectively. Dynamic resolution
changes the area drawn inside that input without changing the cycle.
Shadow rays use the rotation before the step and alpha-tested edges use
the next rotation.

### Mapped buffers and vertex capacity (phase 5G)

The standalone renderer and the editor share NicoEngine's
`render/mapped_buffer.h` for vertex data, staging and the atmosphere
uniform. The executable keeps the first compatible host-visible,
coherent memory type. The editor prefers GPU-local memory for vertices
when the CPU can write to it.

Both start with 8 MiB for vertices. When a scene outgrows the buffer,
the renderer tries twice the required size and then the exact size.
It discards the old allocation and invalidates the upload history only
once a replacement is ready and GPU work has finished. If neither size
fits, it skips the scene geometry for that image and keeps the old
buffer available for subsequent draws.

### Shared Vulkan images and render targets (phase 5H)

The executable and the editor use NicoEngine's `render/real3d_targets.h`
to allocate images, bind their memory and create their views. This includes
mipmapped textures. SWT keeps its depth-only format, single-channel
occlusion and descriptor bindings. The editor also needs stencil views,
colour occlusion and optional temporal histories.

Changing the size or sampling configuration waits for the device and
releases the old targets before allocating replacements, so two full
sets need not fit at once. Descriptor writes wait for the whole set.
If creation fails, the renderer releases partial allocations, clears
the output to black and tries again on the next draw. This also skips
the HDR exposure update for that draw. Unchanged configurations reuse
the targets, including when dynamic resolution only changes the part
drawn within the allocated image.

### Texture uploads (phase 5I)

The executable uses NicoEngine's `render/texture_uploads.h` for the eight
native placeholders, cockpit pictures and skies. It queues each RGBA
image, then records the copies and mip chains before the draw that uses
them. Both presenters wait on the previous frame's fence before recording.
Replaced images and staging buffers survive until that fence on the next
draw. Shutdown also frees any uploads that never reached a draw.

The same 64 MiB staging threshold applies to both renderers. Reaching it
submits the pending batch immediately and waits for the queue. A 4096 by
4096 RGBA image reaches this threshold on its own. SWT keeps its slot
numbering, samplers and descriptor bindings. The 2D layers have a separate update path.

### Texture RAM rows (phase 5J)

The game and the engine use `render/texture_rows.h` to stage writes to the
Model 3 texture memory and record a single Vulkan copy with separate regions.
The executable still gets the written rows directly from the board. It does
not scan the 8 MiB texture memory for changes.

The engine receives whole snapshots from game modules. It uploads the first
one in full, then compares groups of eight rows with the last snapshot it
staged. When several updates arrive before a draw, their ranges accumulate
and the last write to each row wins. This also works when the host skips
an intermediate frame. The module API and snapshot format are unchanged.

## The pieces

| # | Piece | This game |
| --- | --- | --- |
| 1 | Identity | `game_scene.h` (`NAME`, `ID`, `REPO`, `EXE`), `nico_game.cmake` (`NICO_GAME_ID`, `NICO_GAME_BOARD`) |
| 2 | Scene | `src/video/r3d_scene.*`: `R3DSceneBuilder` with `build`, `set_vrom`, `instances()`, and `R3DViewport::build_index`, `shares_world`, `stars` |
| 3 | Frame state | The engine's kit's `R3DFrameState` (`model3/board/r3d_memory.h`), which `src/video/r3d_state.h` includes with what the game adds (`R3DNativeScene` in `extra`, `native_scene`), and the game's snapshots |
| 4 | Material traits | The builder's `R3D_*` vertex flags, which the engine's adapter turns into its materials; `game_scene.h`'s `traits`: what no shadow falls on (`R3D_NO_SHADOW`), what gives off light and casts none (`R3D_LUMINOUS`), and the Death Star's surface (`R3D_DEATH_STAR`: the engine's night side with its lights, `NICO_SURFACE_NIGHT_LIGHTS`, version 8). The world viewport's `depth_fade` (the trench) is the dark the engine fades the scenery into ahead; its `space`, the star field viewport's `stars` and the scene's `star_axes` are the engine's space (version 9). The explosions `r3d_explosions.cpp` draws (`R3D_EXPLOSION`) are the engine's particles of fire (`NICO_PARTICLE_FIRE`, version 10), swapped in by `live_before_build` while the player has Explosions on (`NicoHost::touches_on`). The scene's `glows` (the sabres, bolts and fireballs, `r3d_find_glows`) are the engine's light of what glows; `R3D_SAND` its sand and `R3D_VADER` its glossy black (version 11; `traits` reads the whole vertex: the helmet's page shines harder) |
| 5 | Culled faces | The module keeps them during the main scene build and pairs them with visible faces for Motion Smooth. The standalone game discards them. |
| 6 | Wide screen and HUD | The builder's `set_fov_widened`, `set_view_wide`, told before each frame (`live_before_build`); the HUD out to the sides while it looks like one, held for the phase (`hud_sides.h`: the game's bands, the right ends of the lower ones 24 rows lower, and the HUD's 3D the builder tags, the shield's ring lower; version 12) |
| 7 | Packs and skies | No pack: the game's art is its menus' (Nico HD Packs), not read inside the engine. Its 2D skies are drawn anew (`game_scene.h`, `DRAWN_SKIES`, `setup_skies`: `sky_pack.h`'s procedural clouds, every one marked so in `tilegen.cpp`'s coordinates) while the player has Sky on Procedural (`live_skies`); then too the builder leaves Hoth's sky dome out (`live_before_build`) and `open_sky` gives the engine the colours of the open sky it draws in its place (version 13) |
| 8 | Life | The table's `start`, `hold`, `shown`, `stop` (`live_game.cpp`) |
| 9 | Runtime hooks | `live_host.cpp`: 9 stand-ins, and `stats_frame` and `swt_playing` as the game's own |
| 10 | Controls | The engine's lever module (`NICO_MODULE_LEVER`, its `modules/lever.h`), run by the engine: the table's `controls` gives where the lever is held (the game's own `set_player_aim`, which knows which way up the lever is in a duel), the trigger, the second trigger, the EVENT button and the cabinet's buttons to the game's `Inputs`; a pad's coin and START are the game's `press_coin` and `press_start`; the drive board's force (`g_ffb_shake`) goes to the pad that flies through the engine (`NicoHost::rumble`). `lever_needs` tells the module how much the game widened its view, that the lever's whole travel takes the sight over 1 / 1.2 of it (as `app_input.cpp`), the screen's shape and the buttons' names |
| 11 | Settings | The table's `setting_count`, `setting`, `set`: Sound, Music and Sky (Original or Procedural). The lever's pages (Keyboard, Mouse, Pad) and a pad's vibration are the engine's |
| 12 | Recompiled program | `build/gen` with `files.cmake` and `fns.h`, run on the engine's Model 3 board (`NICO_GAME_KIT board sound motion`: its `model3/board/ppc_rt.h`, with the game's `src/runtime/game_hooks.h`) |
| 13 | Weather | None |

From version 2 the engine's host calls the game's table; from version 6
the frames of pieces 2, 3, 5 and 6 go through it too (`new_source`,
`new_live_frames`, made by the engine's Model 3 adapter in the module);
version 7 is the lever module's; version 8 the renderer's rules for a
surface (the Death Star's) and the dark ahead (the trench); version 9
space: the world in space and the star field, which the engine draws anew;
version 10 the explosions drawn anew while the player has them on; version
11 the light of what glows, Vader's glossy black and Tatooine's sand;
version 12 its HUD out to the sides of a wider picture (`hud_sides.h`);
version 13 Hoth's open sky, the cracks between the scenery's pieces filled
(Fill gaps) and the night sky and the sun's shafts on from the start
(`NicoGame::extras`); version 14 surface relief and the game's calibration
of the engine's effects, `src/video/look.h` (the occlusion by the size of
its worlds and kept off the soldiers and walkers drawn beside the world,
the saturation a player starts with). What the Model 3 adapter reads around each
frame (`live_before_build`, `live_builder`, `live_after_build`,
`live_skies`, `live_objects`, `live_report`) is still C++, compiled with it
into the module, until the API has a part for the board.

## The game as the engine's module: `nico_swt`

The end of `CMakeLists.txt` makes `build/nico_swt.dll` with the engine's
`cmake/nico_game_module.cmake`, taken from the NicoEngine commit this game
pins: this folder's `src/engine/`, the scene builder and 2D compiled as the
adapter reads them (`NICO_IN_ENGINE`), the emulator and the sound as
`nico_game.cmake` lists them, the engine's Model 3 adapter and the game API's
frames. On Windows the recompiled program and the 68000 (`swt_program`,
`swt_musashi`) are object libraries, the same objects `StarWarsTrilogy.exe`
links, compiled with its options, so they are compiled once. Without the
program (no ROM) or on another system, there is no module, and the game
builds as before.

- **Which NicoEngine**: one commit, written with its archive's URL and
  SHA256 in `third_party/deps.txt` and `hub.toml` (the same in both:
  `python tools/pin_engine.py <commit>` writes them). `build.bat`
  (`tools/get_deps.bat`), NicoLauncher and CMake download it as the other
  libraries (about 5 MB). The game itself also compiles a part of it: the
  controls' names and `save/controls.ini` (`frame/settings.cpp`, for OPTIONS >
  CONTROLS > KEYS), as The Lost World does, so the engine is needed to build.
- **A NicoEngine checkout instead**: `-DNICO_ENGINE_DIR=<the checkout>`.
- **Live effects** run only on the main builder. `setup_builder` disables
  them for snapshots.
  `live_builder` enables them for the running game. The player's Explosions
  switch still controls whether that builder advances or clears the effect.
  The `explosions` test checks a synthetic Yavin explosion while snapshots
  are built. The `scene_backs` test checks culled faces and their motion.
  The `scene_output` test compares both output paths across two viewports,
  including texture alpha, hidden faces, model viewing and motion history.
  The `scene_motion` test checks a moving wall when the engine skips one
  game frame. Only tracked scenery gets the extra tick of travel allowance.
- **The checks** use a stand-in for the recompiled program. Linux and macOS
  copy `tests/no_rom` to `build/gen` to link the standalone executable. Windows
  builds the module and checks it exports `nico_game_entry` alone. Only the
  unit tests run.

The library speaks to the engine through the API's plain C tables alone,
so the engine and the game may be built with different compilers. It opens
no device: the engine gives it the controls. `nicoengine.toml` at the top of
this folder says where it is, for the engine (not `hub.toml`, whose keys
NicoLauncher checks). The engine refuses a module of an API version it does
not read, with the reason.

## The recompiler is the engine's

The ROM tool, the analyser and the recompiler are NicoEngine's
`tools/model3/` (its `docs/MODEL3_TOOLS.md`), the same ones every Model 3
game runs. What is this game's is one file, `tools/model3_game.py`: its
ROM's chips and how they interleave, the other sets it recognises, and its
hooks (the sight's: what they call is `src/runtime/aim_hooks.cpp`). Where
its program is (an 8 MB CROM whose first 2 MB the boot code copies to RAM 0)
is what the tools take when a game says nothing.

- **The same commands**: `tools/romtool.py`, `analyze.py` and `recomp.py`
  are three lines each that run the engine's with that file
  (`tools/nico_tools.py`, copied unchanged from the engine's
  `tools/model3/in_game/`), with the same arguments as before, so
  `build.bat`, `build_linux.sh`, `build_mac.sh` and `hub.toml` run what they
  always ran. `tools/ppc.py` is gone with them.
- **Which engine's**: the pinned one, read straight from its archive in
  `third_party/downloads/` (no unpacking). That is why `build.bat` runs
  `get_deps.bat`, and `build_linux.sh` and `build_mac.sh` run the new
  `tools/get_deps.sh`, before extracting the ROM; NicoLauncher fetches every
  file before its first step anyway. `NICOENGINE_DIR` names a NicoEngine
  checkout to take the tools from instead.
- **The ROM table** is still written twice, in `tools/model3_game.py` and
  `src/runtime/rom_zip.cpp`; `tests/rom_table_test.py` now reads the first.
- **`out/missing.txt`** and `tools/extra_entries.txt` add functions as they
  did: the engine's analyser reads both.
- **Checked** on 2026-12-13 with the real ROM: the engine's tools (at
  `3712ebe`, the pinned commit) gave the same `build/gen`, file for file
  (3,736 functions in 94 files), the same `out/` listing, functions and
  report and the same `data/ram_boot.bin` as this game's own scripts did, and
  `romtool.py` the same eight regions.

## Do not delete or rename

The engine compiles these and calls them by name. Changing one breaks the
game's module, not the game's own program.

**Files it compiles:** `src/video/` `r3d_scene.cpp`,
`r3d_screen.cpp`, `r3d_world.cpp`, `tilegen.cpp`, `sky_pack.cpp`,
`image_io.cpp`, `r3d_explosions.cpp`; `src/audio/explosion_sound.cpp`,
`src/runtime/env_switches.cpp`; and the files listed in `nico_game.cmake`
(`NICO_GAME_LIVE_SOURCES`, the Z80 and the Musashi cores), and the engine's
Model 3 board, sound and motion kits (`NICO_GAME_KIT`). A file moved or
split there is fixed in `nico_game.cmake`, in the same pull request.

**The scene builder** (`r3d_scene.h`): `R3DSceneBuilder::build`, `set_vrom`,
`instances()`, `set_procedural_sky`, `set_fov_widened`, `set_view_wide`;
`R3DViewport::build_index`, `shares_world`, `stars`, `trans_first`,
`trans_count`; `R3DInstance::opaque`; `R3DVertex::tex`; the flags
`R3D_NO_SHADOW`, `R3D_LUMINOUS` and the material ones; `r3d_set_swt_duel`,
`r3d_set_swt_stage`, `r3d_set_swt_explosions`. `instances()` and
`build_index` are used by nothing in the game itself.

**The game on the board** (`runtime.h`, `inputs.h`, `options.h`; the board
is the engine's kit, with the game's part of it in `runtime.cpp`):
`board_setup`, `game_thread`, `set_unseen`, `load_rom`, `g_crom`, `g_banked`, `g_vrom`, `g_drive_rom`,
`g_data_dir`, `g_ram`, `RAM_SIZE`, `g_sound`, `g_audio`, `g_eeprom`,
`g_hold`, `g_quit`, `g_parked`, `g_boot_skip`,
`g_skip_attract`, `g_realtime`, `g_qpf`, `g_start_time`, `g_sight_scale`,
`g_wide_view`, `g_wide_applied`, `g_swt_duel`, `g_swt_top_state`,
`g_ffb_shake`, `g_inputs` (`coin`, `start`, `trigger`, `offscreen`, `event`,
`test`, `service`), `set_player_aim`, `press_coin`, `press_start`,
`join_update`, `rd8`, `rd32`, `disk_flush`, `Options` (`cubic_samples`,
`rear_boost`, `speakers`, `show_boot`), `Scsp::set_cubic`,
`swt_env_on`.

**What `live_host.cpp` stands for** (declared by the game, defined by its
window's files the engine leaves out): `g_opt`, `frame_log`, `stats_frame`,
`stats_game_cheated`, `stats_enter`, `telemetry_frame`, `gun_outputs_frame`,
`gun_outputs_midi`, `swt_playing`. A new function the runtime calls from one
of those files needs a stand-in there too.

## Shared with the game's own window, and written twice

`swt_playing` (a game being played: `stats.cpp`) and what `stats_frame`
reads of the stage and the duel are written in both `stats.cpp` and
`live_host.cpp`; the lever's reading of the keyboard, the mouse and a pad
is the game's window's (`app_input.cpp`, `gamepad.cpp`) and the engine's
lever module. Worth watching when they change.
