#pragma once
// Environment variables on Linux and Windows (MinGW has no setenv).
#include <cstdlib>
#include <string>

namespace plat {
inline void set_env(const char* k, const std::string& v) {
#ifdef _WIN32
    _putenv_s(k, v.c_str());
#else
    setenv(k, v.c_str(), 1);
#endif
}
inline void unset_env(const char* k) {
#ifdef _WIN32
    _putenv_s(k, "");   // an empty value removes it on Windows
#else
    unsetenv(k);
#endif
}
} // namespace plat
