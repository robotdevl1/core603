// The window and its Vulkan renderer (window.h). Moved from main.cpp (core
// split step 6a). Our code (MIT).
#include "core/app/window.h"
#include "core/platform/gpu_driver.h"
#include <SDL3/SDL_vulkan.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#ifdef __ANDROID__
#include <jni.h>
#include <android/native_window_jni.h>
#include <vulkan/vulkan_android.h>
#endif

namespace app {

#ifdef __ANDROID__
std::string native_lib_dir() {
    JNIEnv* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    jobject act = static_cast<jobject>(SDL_GetAndroidActivity());
    if (!env || !act) return "";
    std::string out;
    jclass cls = env->GetObjectClass(act);
    jmethodID m = env->GetMethodID(cls, "getApplicationInfo", "()Landroid/content/pm/ApplicationInfo;");
    jobject ai = m ? env->CallObjectMethod(act, m) : nullptr;
    if (ai && !env->ExceptionCheck()) {
        jclass aic = env->GetObjectClass(ai);
        jfieldID f = env->GetFieldID(aic, "nativeLibraryDir", "Ljava/lang/String;");
        jstring js = f ? static_cast<jstring>(env->GetObjectField(ai, f)) : nullptr;
        if (js) {
            const char* c = env->GetStringUTFChars(js, nullptr);
            if (c) { out = c; env->ReleaseStringUTFChars(js, c); }
            env->DeleteLocalRef(js);
        }
        env->DeleteLocalRef(aic);
    }
    if (env->ExceptionCheck()) env->ExceptionClear();
    if (ai) env->DeleteLocalRef(ai);
    env->DeleteLocalRef(cls);
    env->DeleteLocalRef(act);
    return out;
}
#endif

bool Window::open(const std::string& title, int win_w, int win_h, bool fullscreen, std::string& gpu_driver,
                  const std::function<void()>& save_settings) {
    std::string err;
#ifndef __ANDROID__
    (void)gpu_driver; (void)save_settings;   // (Android's driver only)
#endif
#ifdef __ANDROID__
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");   // else SDL lets a resizable window turn upright
#endif
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD | SDL_INIT_JOYSTICK | SDL_INIT_HAPTIC)) { fprintf(stderr, "SDL: %s\n", SDL_GetError()); return false; }
    SDL_WindowFlags flags = SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    if (fullscreen) flags |= SDL_WINDOW_FULLSCREEN;
    win = SDL_CreateWindow(title.c_str(), win_w, win_h, flags);
    if (!win) { fprintf(stderr, "SDL window: %s\n", SDL_GetError()); return false; }
    Uint32 n_ext = 0;
    const char* const* sdl_exts = SDL_Vulkan_GetInstanceExtensions(&n_ext);
    std::vector<const char*> exts(sdl_exts, sdl_exts + n_ext);
    // Android, Adreno: the player's own Vulkan driver (Settings > Display > GPU driver;
    // TECHNICAL 17 "Custom GPU drivers"), tried before the renderer takes it; one that
    // fails is dropped (settings back to System). drivers/trying names the driver while
    // it is new: still there at the next start, the driver stopped the app: dropped too
#ifdef __ANDROID__
    const char* internal = SDL_GetAndroidInternalStoragePath();
    drivers_root = std::string(internal ? internal : ".") + "/drivers";
    driver_trying = drivers_root + "/trying";
    {
        auto drop = [&](const std::string& why) {
            driver_note = why;
            printf("GPU driver: %s\n", why.c_str());
            gpu_driver.clear();
            save_settings();
        };
        if (FILE* f = fopen(driver_trying.c_str(), "r")) {
            char name[256] = {};
            if (!fgets(name, sizeof name, f)) name[0] = 0;
            fclose(f);
            remove(driver_trying.c_str());
            name[strcspn(name, "\r\n")] = 0;
            drop(std::string("The driver ") + name + " stopped the app: back to System.");
        }
        plat::gpu_driver::Driver d;
        if (!gpu_driver.empty() && !plat::gpu_driver::find(drivers_root, gpu_driver, d))
            drop("The chosen driver is no longer installed: back to System.");
        else if (!gpu_driver.empty()) {
            std::string e, gpu_name;
            // M3_GPU_DRIVER_DIRECT=1 (--env): opened directly, not through libadrenotools (a test)
            const char* force = getenv("M3_GPU_DRIVER_DIRECT");
            const bool direct = force && *force == '1';
            void* gipa = plat::gpu_driver::open(drivers_root, d, direct, native_lib_dir(), std::string(internal ? internal : "."), e);
            if (gipa && plat::gpu_driver::probe(gipa, gpu_name, e)) {
                if (FILE* f = fopen(driver_trying.c_str(), "w")) { fprintf(f, "%s\n", d.label().c_str()); fclose(f); driver_trial = true; }
                gpu.use_loader(reinterpret_cast<PFN_vkGetInstanceProcAddr>(gipa));
                driver_used = d.label();
                printf("GPU driver: %s (%s), %s\n", d.label().c_str(), d.dir.c_str(), gpu_name.c_str());
            } else drop("The driver " + d.label() + " did not start (" + e + "): back to System.");
        }
    }
#endif
#ifdef __ANDROID__
    gpu.pipeline_file = "cache/pipelines.bin";   // (the folder: run.cpp makes it)
#endif
    if (const char* f = getenv("M3_PIPELINE_FILE")) gpu.pipeline_file = f;   // debug: here too, or "" for none
    if (!gpu.init(exts, err)) {
        fprintf(stderr, "%s\n", err.c_str());
#ifdef __ANDROID__
        if (!driver_used.empty()) {   // the next start on the phone's own driver
            remove(driver_trying.c_str());
            printf("GPU driver: %s failed (%s): System from the next start\n", driver_used.c_str(), err.c_str());
            gpu_driver.clear();
            save_settings();
        }
#endif
        return false;
    }
    SDL_AddEventWatch([](void*, SDL_Event* ev) {
        if (ev->type == SDL_EVENT_WILL_ENTER_BACKGROUND) { in_background = true; away_hold = true; }
        else if (ev->type == SDL_EVENT_DID_ENTER_FOREGROUND) { in_background = false; came_back = true; }
        return true;
    }, nullptr);
    VkSurfaceKHR surface = VK_NULL_HANDLE;
#ifdef __ANDROID__
    while (!(surface = make_surface())) { SDL_PumpEvents(); SDL_Delay(50); }
#else
    if (!(surface = make_surface())) { fprintf(stderr, "surface: %s\n", SDL_GetError()); return false; }
#endif
    SDL_GetWindowSizeInPixels(win, &pw, &ph);
    if (!gpu.attach_surface(surface, pw, ph, err)) {
#ifdef __ANDROID__
        if (err.empty()) printf("surface: lost while the swapchain was made; made again when the window is back\n");
        else
#endif
        { fprintf(stderr, "%s\n", err.c_str()); return false; }
    }
    gpu.remake_surface = [this] { return make_surface(); };   // Android: the window comes back after the app was left
    printf("GPU: %s%s\n", gpu.device_name.c_str(), gpu.vulkan11() ? " (Vulkan 1.1: render passes)" : "");
    return true;
}

bool Window::have_native_window() const {
#ifdef __ANDROID__
    return !in_background && SDL_GetPointerProperty(SDL_GetWindowProperties(win), SDL_PROP_WINDOW_ANDROID_WINDOW_POINTER, nullptr) != nullptr;
#else
    return true;
#endif
}

// the surface: on Android made here from a window we hold ourselves (SDL_Vulkan_CreateSurface
// reads SDL's window, which the activity's thread sets to null when the surface goes, while the
// property above stays: started with the phone locked, the window went between the check and
// the call and the driver crashed on a null window; TECHNICAL 17 "Started with the phone locked")
VkSurfaceKHR Window::make_surface() {
        VkSurfaceKHR s = VK_NULL_HANDLE;
        if (!have_native_window()) return VK_NULL_HANDLE;
#ifdef __ANDROID__
        JNIEnv* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
        jobject act = static_cast<jobject>(SDL_GetAndroidActivity());
        if (!env || !act) return VK_NULL_HANDLE;
        jclass cls = env->GetObjectClass(act);   // the game's activity (org.core603.GameActivity): SDLActivity's static getNativeSurface
        jmethodID m = env->GetStaticMethodID(cls, "getNativeSurface", "()Landroid/view/Surface;");
        jobject js = m ? env->CallStaticObjectMethod(cls, m) : nullptr;
        if (env->ExceptionCheck()) { env->ExceptionClear(); js = nullptr; }
        ANativeWindow* w = js ? ANativeWindow_fromSurface(env, js) : nullptr;   // our own reference (null: no surface)
        if (js) env->DeleteLocalRef(js);
        env->DeleteLocalRef(cls);
        env->DeleteLocalRef(act);
        if (!w) return VK_NULL_HANDLE;
        // from the loader the renderer uses (volk), not SDL's: a custom driver's instance
        auto create = reinterpret_cast<PFN_vkCreateAndroidSurfaceKHR>(vkGetInstanceProcAddr(gpu.instance(), "vkCreateAndroidSurfaceKHR"));
        VkAndroidSurfaceCreateInfoKHR ci{};
        ci.sType = VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR;
        ci.window = w;
        if (!create || create(gpu.instance(), &ci, nullptr, &s) != VK_SUCCESS) s = VK_NULL_HANDLE;
        ANativeWindow_release(w);   // the Vulkan surface holds its own
        return s;
#else
        return SDL_Vulkan_CreateSurface(win, gpu.instance(), nullptr, &s) ? s : VK_NULL_HANDLE;
#endif
}

// A desktop may take HDR10 pictures for a plain screen too (GNOME's Wayland does, and
// makes them plain): there SDL tells the screen's own state. Elsewhere (X11, so gamescope)
// it knows nothing, and the Vulkan surface's offer is all there is (TECHNICAL 5m)
bool Window::screen_hdr() const {
    const char* d = SDL_GetCurrentVideoDriver();
    if (!d || (strcmp(d, "wayland") && strcmp(d, "windows"))) return true;
    return SDL_GetBooleanProperty(SDL_GetWindowProperties(win), SDL_PROP_WINDOW_HDR_ENABLED_BOOLEAN, false);
}

void Window::driver_drew(double now) {
#ifdef __ANDROID__
    if (driver_trial && now > 8) {   // the new driver has drawn for a while: no longer on trial
        driver_trial = false;
        remove(driver_trying.c_str());
    }
#else
    (void)now;
#endif
}

void Window::close() {
    gpu.shutdown();
    if (win) SDL_DestroyWindow(win);
    win = nullptr;
}

} // namespace app
