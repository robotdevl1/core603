#pragma once
// Windows: the window's program (a GUI program, no console of its own)
// prints into the command prompt it was started from, if any (--help, logs).
// Elsewhere nothing to do.
namespace plat {
void attach_parent_console();   // console.cpp
}
