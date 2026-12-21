#pragma once
// The program's name as the core gives it to others (the Vulkan driver's
// application name, the settings file's first line): the game's
// GameModule::name(), set once by app::run / app::headless before anything
// uses it (core split, TECHNICAL 18 "phase 1's finish").
#include <string>

namespace plat {
inline std::string& app_name() { static std::string n = "core603"; return n; }
}
