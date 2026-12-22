#pragma once
// The window and its Vulkan renderer (SDL3): made, its surface (on Android
// made from the window we hold ourselves), the player's own GPU driver on
// Android (Settings > Display > GPU driver; TECHNICAL 17 "Custom GPU
// drivers"), and the app's life on Android (away / back).
// The app shell's (core); moved from main.cpp (core split step 6a). Our code (MIT).
#include "core/video/vk_renderer.h"
#include <SDL3/SDL.h>
#include <atomic>
#include <functional>
#include <string>

namespace app {

class Window {
public:
    SDL_Window* win = nullptr;
    m3::VkRenderer gpu;
    // the window's size in pixels after open()
    int pw = 0, ph = 0;
    // Android, Adreno: the driver tried (TECHNICAL 17): why the chosen one was not
    // used; its name when used; where they are kept; drivers/trying written this run
    std::string driver_note, driver_used, drivers_root, driver_trying;
    bool driver_trial = false;
    // the app left (Android: home, screen off, a call): set at once by an event
    // watch (the main thread is blocked by SDL until the app is back). in_background:
    // no surface may be made; away_hold: the game thread holds until the main loop
    // has seen the return (came_back; SDL 3.2 never queues the app's life events)
    static inline std::atomic<bool> in_background{false}, away_hold{false}, came_back{false};

    // SDL started, the window made at w x h (fullscreen), the renderer and its
    // surface; gpu_driver: the setting (cleared through drop_driver when it fails).
    // false: the reason printed (the program ends)
    bool open(const std::string& title, int w, int h, bool fullscreen, std::string& gpu_driver,
              const std::function<void()>& save_settings);
    // Android: the app's window there (a surface may be made)
    bool have_native_window() const;
    // Android: drivers/trying removed once the new driver has drawn a while
    void driver_drew(double now);
    bool screen_hdr() const;   // the screen is in HDR mode, as far as SDL can say
    void close();
private:
    VkSurfaceKHR make_surface();
};

#ifdef __ANDROID__
// the app's native library folder (ApplicationInfo.nativeLibraryDir): libadrenotools'
// hooks are there (the APK's libraries unpacked: useLegacyPackaging)
std::string native_lib_dir();
#endif

} // namespace app
