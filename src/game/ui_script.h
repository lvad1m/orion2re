#pragma once

#include <string>

#include "startup_options.h"

struct SDL_Window;
struct SDL_Renderer;

// A UI script (debug builds, startup option ui-script): the game runs with its screens in an offscreen window
// without sound, and a text file presses keys, clicks and saves screenshots, so screens can be checked unattended
// without touching the user's desktop. One command per line, '#' starts a comment:
//   wait <ms>          pause
//   key <name>         press and release a key (SDL key name: F11, Return, Escape, Space, 1, A; Alt+A: with Alt held)
//   click <x> <y>      left click at window pixel coordinates (the screenshot's pixels)
//   dclick <x> <y>     left double click (two presses, the second with SDL's click count 2)
//   rclick <x> <y>     right click
//   move <x> <y>       move the mouse
//   wheel <x> <y> <n>  move the mouse there, then turn the wheel n notches (positive = up, negative = down)
//   shot <file>        save the next presented frame as a BMP (relative to the script's directory)
//   log <text>         a line in the game log
//   waitdate <ms>      wait until the stardate differs from the one at the last click (a turn has passed), at most ms;
//                      without a new turn by then a window waits for an answer: saves stuck.bmp and goes to the last command
//   waitdate <ms> <n>  the same, but a new turn skips the next n commands, and without one the script goes on with them
//   mentat <file>      append the mentat's Recommend and advice and the player's own numbers as UTF-8 text
//   copy <file> <name> copy a file of the game's directory (a save) next to the script
//   quit               ask the game to exit
// The script never draws from game_random and changes nothing but input, so a game behaves as with a player
// (`mentat` reads as the F11 panel does).
namespace ui_script {
#if defined(ORION2RE_DEBUG_BUILD)
    // Reads the script and selects the offscreen video and dummy audio drivers; before SDL_Init.
    bool Prepare(const startup::s_startup_options* options, std::string* error);
    bool Is_Enabled();
    // Main thread, from the window event pump: pushes the next input events. True when a frame should be presented.
    bool Step(SDL_Window* window);
    // Game thread, between two frames: writes the mentat's text. The mentat reckons on the live game and puts it back, so on the main
    // thread the game could draw, or save, the state it stood in halfway (a treasury less the price of a leader only advised).
    void On_Game_Frame();
    // Main thread, after the frame is drawn and before it is presented: saves a requested screenshot.
    void On_Present(SDL_Renderer* renderer);
#endif
} // namespace ui_script
