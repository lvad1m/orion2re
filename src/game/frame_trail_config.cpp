#include "pch.h"

#include "game/frame_trail.h"

// Configuration global bound from specs/config/main.json5 (namespace "spy"), kept apart from frame_trail.cpp like the other *_config.cpp
// files (docs/LocalLLM/mechanics.md 3.5.5).
namespace frame_trail {

    bool enabled = false;

} // namespace frame_trail
