// Files on Linux and Windows (fs.h). windows.h stays here: its macros
// (near, far, min, max...) must not reach the rest of the program.
#include "fs.h"
#include <cstdio>
#ifdef _WIN32
#include <windows.h>
#endif

namespace plat {
bool replace_file(const std::string& from, const std::string& to) {
#ifdef _WIN32
    return MoveFileExA(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
#else
    return rename(from.c_str(), to.c_str()) == 0;
#endif
}
} // namespace plat
