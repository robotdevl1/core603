// core603_demo_headless: the core's headless tool (app::headless) around a
// game that knows no set (demo_module.h). Our code (MIT).
#include "demo_module.h"

int main(int argc, char** argv) {
    demo::Module& game = *new demo::Module;
    return app::headless(game, argc, argv);
}
