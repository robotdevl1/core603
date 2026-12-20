#pragma once
// Custom Vulkan drivers on Android (issue #3; TECHNICAL 17 "Custom GPU drivers"):
// a driver zip the player installs (Mesa's Turnip, a Qualcomm driver from
// another phone, Mesa's PanVK built for Mali's kbase) is unpacked into
// <app's internal files>/drivers/<name>/ and, when chosen, used in place of
// the phone's own libvulkan, through libadrenotools: it loads the system's
// libvulkan in a linker namespace of its own (one that reaches the system's
// libraries, libcutils and the like, which drivers built for Android need) and
// hooks its loading of the vendor's "vulkan.*.so" HAL module, our library loaded
// instead. Nothing in that is Qualcomm's (only libadrenotools' other features,
// unused, are), so Mali phones go the same way. Should libadrenotools fail, the
// library is opened directly (open_library): enough for a driver that needs only
// the NDK's public libraries.
//
// The list / install / remove parts are plain files and zips (any platform:
// the tests use them); open() is Android's alone.
#include <cstddef>
#include <cstdint>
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

constexpr uint32_t VENDOR_QUALCOMM = 0x5143, VENDOR_ARM = 0x13B5;
// whether Settings shows the GPU driver rows for this GPU maker (PCI vendor id):
// Adreno and Mali, the GPUs with Mesa drivers built for Android (Turnip, PanVK)
inline bool supported(uint32_t vendor) { return vendor == VENDOR_QUALCOMM || vendor == VENDOR_ARM; }

#ifndef _WIN32
// a Vulkan driver library opened directly (dlopen): its vk_icdGetInstanceProcAddr,
// its vkGetInstanceProcAddr, or an Android HAL module's ("HMI": device "vk0"
// opened, its GetInstanceProcAddr; Turnip's vulkan.ad07xx.so is one). As a void*
// (a PFN_vkGetInstanceProcAddr); null with err on failure. Also headless' M3_VK_DRIVER.
void* open_library(const std::string& path, std::string& err);
#endif

#ifdef __ANDROID__
// the driver's vkGetInstanceProcAddr (as a void*, a PFN_vkGetInstanceProcAddr),
// through libadrenotools, or directly (open_library) if that fails or when direct;
// hook_dir: the app's native library folder (where libmain_hook.so is, unpacked:
// useLegacyPackaging), tmp_dir: a writable folder (only used before Android 10).
// Null with err on failure.
void* open(const std::string& root, const Driver& d, bool direct, const std::string& hook_dir, const std::string& tmp_dir, std::string& err);
// a short trial of a vkGetInstanceProcAddr: an instance made and a Vulkan 1.1
// GPU found, then all destroyed; false with err (the driver not to be used)
bool probe(void* gipa, std::string& gpu_name, std::string& err);
#endif

} // namespace plat::gpu_driver
