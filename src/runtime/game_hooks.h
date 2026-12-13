// What the recompiled program's hooks call of this game's own (the hooks are
// tools/model3_game.py's: the code NicoEngine's recompiler puts after a few of
// the game's instructions): the engine's board kit runtime (NicoEngine's
// model3/board/ppc_rt.h) includes this header by its name. The sight's hooks
// are in aim_hooks.cpp.
#pragma once
#include <cstdint>

uint32_t rt_aim_angle(int axis, uint32_t a); // sight yaw (0) / pitch (1) from the lever: finer, yaw widened
double rt_ground_aim(int axis, double v);     // sight x (0) / y (1) on the ground from the lever: finer, x widened
double rt_base_aim(int axis, double v, double mul);   // the same in Hoth's base (mul: the game's multiplier)
