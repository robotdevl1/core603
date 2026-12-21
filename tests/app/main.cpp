// core603_demo: the core's window (app::run) around a game that knows no set
// (demo_module.h). Our code (MIT).
#include "demo_module.h"
#include <SDL3/SDL_main.h>   // Windows: WinMain calls our main; Android: SDL's activity calls it

int main(int argc, char** argv) {
    demo::Module& game = *new demo::Module;   // never freed, as a game's (its threads may outlive run)
    return app::run(game, argc, argv);
}
