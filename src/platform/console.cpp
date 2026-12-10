// See console.h.
#include "console.h"
#ifdef _WIN32
#include <cstdio>
#include <windows.h>
#endif

namespace plat {
void attach_parent_console() {
#ifdef _WIN32
    if (GetFileType(GetStdHandle(STD_OUTPUT_HANDLE)) != FILE_TYPE_UNKNOWN) return;   // already sent somewhere (a pipe, a file)
    if (!AttachConsole(ATTACH_PARENT_PROCESS)) return;   // started from Explorer: no console, nothing printed
    freopen("CONOUT$", "w", stdout);
    freopen("CONOUT$", "w", stderr);
#endif
}
} // namespace plat
