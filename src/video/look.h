// How strong NicoEngine's effects are for this game when a player turns
// them on: its calibration (the engine's frame/source.h, nico::Look),
// compiled into the engine with the game's module (the game's own program
// keeps its own renderer for now). Written by the engine's editor (Game >
// Calibrate the effects): change it there
#pragma once

namespace look {

// SUN: 1 the strongest (the sun +45%, the shade 40% darker), less keeps detail in the shade
constexpr float SUN = 1.00f;

// SELF_LIT: how bright a self-lit polygon without a shade of its own is drawn: 1 as coloured
constexpr float SELF_LIT = 1.50f;

// CONTRAST: how much of a gentle S-curve about the mid-tones the world's picture takes (0: as drawn)
constexpr float CONTRAST = 0.00f;

// HDR_KNEE: HDR lighting: where the highlights start to roll off towards white
constexpr float HDR_KNEE = 0.80f;

// HDR_LEAST: HDR lighting: the least exposure a bright scene is given (1: never darker than drawn)
constexpr float HDR_LEAST = 0.90f;

// SKY_GLOW: bloom: how much of a bright sky glows away from the sun (0.2: around the sun; 1: all of it)
constexpr float SKY_GLOW = 0.20f;

// SHADOW_DEPTH: sun shadows: how much of the sun's light a shadow cuts (1: all of it)
constexpr float SHADOW_DEPTH = 0.75f;

// SHADOW_RANGE: sun shadows: how far ahead of the camera they are drawn, in the world's units
constexpr float SHADOW_RANGE = 220.0f;

// SHADOW_INDOORS: sun shadows: none in a world smaller than this, taken to be indoors (0: in every one)
constexpr float SHADOW_INDOORS = 120.0f;

// AO_RADIUS: ambient occlusion: its radius in the world's units (0: by the size of the world)
constexpr float AO_RADIUS = 0.0f;

// AO_LOW, AO_HIGH: ambient occlusion: it fades out between these heights above the ground (0: at no height)
constexpr float AO_LOW = 0.0f;
constexpr float AO_HIGH = 0.0f;

// AO_TRACED: ambient occlusion with ray tracing: how much the rays that meet something darken
constexpr float AO_TRACED = 2.00f;

// AO_ACTORS: ambient occlusion with ray tracing: the rays also meet the models that move
constexpr bool AO_ACTORS = true;

// ACTORS_SOLID: ray tracing: the models that move stop the sun's rays whole (their cut-outs, their glass, at any height)
constexpr bool ACTORS_SOLID = false;

// ALPHA_DLAA: DLAA and DLSS: the 3D image's alpha goes through DLAA too (exact outlines against the picture behind)
constexpr bool ALPHA_DLAA = true;

// LAMP_TURNS: two players' torches take turns with the spotlight, a game frame each: both drawn steady
constexpr bool LAMP_TURNS = false;

// AO_RAYS: ambient occlusion with ray tracing: the rays each pixel sends (fewer cost the graphics card less)
constexpr int AO_RAYS = 6;

// SHADOW_RAYS: traced sun shadows: the rays over the sun's disc at a soft edge (under 8: the four on its rim)
constexpr int SHADOW_RAYS = 4;

// AO_SHARE, AO_MOST: ambient occlusion by the size of the world: that share of its farthest scenery, at most so many units
constexpr float AO_SHARE = 0.040f;
constexpr float AO_MOST = 12.0f;

// AO_TRACED_CAP: ambient occlusion with ray tracing: the rays no longer than its radius on screen (small worlds)
constexpr bool AO_TRACED_CAP = true;

// AO_WITH_WORLD: ambient occlusion: it falls on the views drawn with the world's camera beside it too
constexpr bool AO_WITH_WORLD = false;

// RELIEF_REACH: surface relief: how far from the camera the textures read as relief, in the world's units
constexpr float RELIEF_REACH = 120.0f;

// SATURATION: the colour saturation a player starts with (1: as the game drew it)
constexpr float SATURATION = 0.80f;

}   // namespace look
