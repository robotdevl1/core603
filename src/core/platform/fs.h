#pragma once
// Files on Linux and Windows. On Windows the programs' manifest makes the
// narrow (char) file calls take UTF-8 (tools/windows/), so paths stay
// std::string everywhere.
#include <string>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#endif

namespace plat {
// one folder (its parent must exist); false if it could not be made (it may already be there)
inline bool make_dir(const std::string& p) {
#ifdef _WIN32
    return _mkdir(p.c_str()) == 0;
#else
    return mkdir(p.c_str(), 0755) == 0;
#endif
}
// move a file over another (replacing it): POSIX rename does; Windows' rename
// fails when the target exists. true when done.
bool replace_file(const std::string& from, const std::string& to);   // fs.cpp
} // namespace plat
