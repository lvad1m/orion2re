#include "pch.h"

#include "game/chronicle.h"

// Configuration global bound from specs/config/main.json5 (group interface, namespace "interface"), kept apart from
// chronicle.cpp like the other *_config.cpp files. Local to this machine: not synchronized.
namespace chronicle {

    bool enabled = false;

} // namespace chronicle
