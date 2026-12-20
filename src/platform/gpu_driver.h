#pragma once
// Custom Vulkan drivers on Android (issue #3; TECHNICAL 17 "Custom GPU drivers"):
// a driver zip the player installs (Mesa's Turnip, or a Qualcomm driver from
// another phone) is unpacked into <app's internal files>/drivers/<name>/ and,
// when chosen, opened through libadrenotools in place of the phone's own
// libvulkan. Adreno only: libadrenotools hooks Qualcomm's driver loading.
//
// The list / install / remove parts are plain files and zips (any platform:
// the tests use them); open() is Android's alone.
#include <cstddef>
#include <string>
#include <vector>

namespace plat::gpu_driver {

struct Driver {
    std::string dir;        // its folder's name under the drivers folder (settings' gpu_driver)
    std::string name;       // meta.json's name, or the library's file name
    std::string version;    // meta.json's driverVersion (or packageVersion), may be empty
    std::string library;    // the .so to load (meta.json's libraryName)
    std::string label() const { return version.empty() ? name : name + " " + version; }
    std::string short_name() const;   // for a menu's value: "Mesa Turnip driver v26.0.0 - R8" -> "Turnip v26.0.0 R8" (at most 18)
};

// the drivers installed under root (each folder with a library), by name
std::vector<Driver> list(const std::string& root);
// the one installed in root/dir; false if it is gone or has no library
bool find(const std::string& root, const std::string& dir, Driver& out);
// a driver zip (its bytes) unpacked into root/<folder>; a driver of the same
// name and version is replaced. The zip holds meta.json (the usual driver
// zip: name, driverVersion, libraryName) or else exactly one .so.
// Returns the driver, or false with err said for the player.
bool install(const void* zip, size_t size, const std::string& root, Driver& out, std::string& err);
// root/dir and what is in it removed
bool remove(const std::string& root, const std::string& dir);

#ifdef __ANDROID__
// the driver's vkGetInstanceProcAddr (as a void*, a PFN_vkGetInstanceProcAddr),
// through libadrenotools; hook_dir: the app's native library folder (where
// libmain_hook.so is, unpacked: useLegacyPackaging), tmp_dir: a writable folder
// (only used before Android 10). Null with err on failure.
void* open(const std::string& root, const Driver& d, const std::string& hook_dir, const std::string& tmp_dir, std::string& err);
// a short trial of a vkGetInstanceProcAddr: an instance made and a Vulkan 1.1
// GPU found, then all destroyed; false with err (the driver not to be used)
bool probe(void* gipa, std::string& gpu_name, std::string& err);
#endif

} // namespace plat::gpu_driver
