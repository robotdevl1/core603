// Custom Vulkan drivers on Android (gpu_driver.h; TECHNICAL 17 "Custom GPU drivers").
#include "gpu_driver.h"
#include "app_name.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include "miniz.h"
#ifndef _WIN32
#include <dlfcn.h>
#endif
#ifdef __ANDROID__
#include <adrenotools/driver.h>
#include <volk.h>
#endif

namespace fs = std::filesystem;

namespace plat::gpu_driver {
namespace {

// a string value of a JSON object's key (the drivers' meta.json is one flat
// object); empty if missing. Escapes: \" \\ \/ kept as the character, others dropped.
std::string json_string(const std::string& text, const char* key) {
    const std::string k = std::string("\"") + key + "\"";
    size_t p = 0;
    while ((p = text.find(k, p)) != std::string::npos) {
        size_t q = p + k.size();
        while (q < text.size() && isspace(uint8_t(text[q]))) q++;
        if (q >= text.size() || text[q] != ':') { p = q; continue; }
        q++;
        while (q < text.size() && isspace(uint8_t(text[q]))) q++;
        if (q >= text.size() || text[q] != '"') return "";   // a number or object: not wanted here
        std::string out;
        for (q++; q < text.size() && text[q] != '"'; q++) {
            if (text[q] == '\\' && q + 1 < text.size()) {
                q++;
                if (text[q] == '"' || text[q] == '\\' || text[q] == '/') out += text[q];
                continue;
            }
            out += text[q];
        }
        return out;
    }
    return "";
}

std::string json_escape(const std::string& s) {
    std::string o;
    for (char c : s) { if (c == '"' || c == '\\') o += '\\'; if (uint8_t(c) >= 0x20) o += c; }
    return o;
}

std::string read_text(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

// a folder name from the driver's name: letters, digits, . _ - kept
std::string folder_name(const std::string& label) {
    std::string o;
    for (char c : label) {
        bool keep = isalnum(uint8_t(c)) || c == '.' || c == '_' || c == '-';
        if (keep) o += c;
        else if (!o.empty() && o.back() != '_') o += '_';
    }
    while (!o.empty() && (o.back() == '_' || o.back() == '.')) o.pop_back();
    while (!o.empty() && o[0] == '.') o.erase(0, 1);   // never hidden, never ".."
    if (o.size() > 60) o.resize(60);
    return o.empty() ? "driver" : o;
}

bool read_meta(const fs::path& folder, Driver& d) {
    std::error_code ec;
    if (!fs::is_regular_file(folder / "meta.json", ec)) return false;
    const std::string t = read_text(folder / "meta.json");
    d.dir = folder.filename().string();
    d.name = json_string(t, "name");
    d.version = json_string(t, "driverVersion");
    if (d.version.empty()) d.version = json_string(t, "packageVersion");
    d.library = json_string(t, "libraryName");
    if (d.name.empty()) d.name = d.library;
    return !d.library.empty() && d.library.find("..") == std::string::npos && fs::is_regular_file(folder / d.library, ec);
}

} // namespace

std::string Driver::short_name() const {
    std::string out;
    std::istringstream words(name);
    for (std::string w; words >> w;) {
        std::string l = w;
        for (char& c : l) c = char(tolower(uint8_t(c)));
        if (l == "mesa" || l == "driver" || l == "-") continue;
        out += (out.empty() ? "" : " ") + w;
    }
    if (out.empty()) out = name;
    if (out.size() > 18) out = out.substr(0, 17) + "\xe2\x80\xa6";   // ...
    return out;
}

std::vector<Driver> list(const std::string& root) {
    std::vector<Driver> out;
    std::error_code ec;
    for (auto& e : fs::directory_iterator(root, ec)) {
        Driver d;
        const std::string n = e.path().filename().string();
        if (e.is_directory(ec) && n.find(".part") == std::string::npos && read_meta(e.path(), d)) out.push_back(d);
    }
    std::sort(out.begin(), out.end(), [](const Driver& a, const Driver& b) { return a.label() < b.label(); });
    return out;
}

bool find(const std::string& root, const std::string& dir, Driver& out) {
    if (dir.empty() || dir.find('/') != std::string::npos || dir.find("..") != std::string::npos) return false;
    return read_meta(fs::path(root) / dir, out);
}

bool install(const void* zip, size_t size, const std::string& root, Driver& out, std::string& err) {
    mz_zip_archive za{};
    if (!mz_zip_reader_init_mem(&za, zip, size, 0)) { err = "not a zip file"; return false; }
    struct Closer { mz_zip_archive* z; ~Closer() { mz_zip_reader_end(z); } } closer{&za};
    const int n = int(mz_zip_reader_get_num_files(&za));
    auto name_of = [&](int i) {
        char buf[1024];
        mz_zip_reader_get_filename(&za, mz_uint(i), buf, sizeof buf);
        return std::string(buf);
    };
    // where the driver is in the zip: meta.json's folder (the shallowest), or the one .so's
    std::string base, meta, lone_so;
    int sos = 0;
    for (int i = 0; i < n; i++) {
        if (mz_zip_reader_is_file_a_directory(&za, mz_uint(i))) continue;
        const std::string f = name_of(i);
        const size_t sl = f.rfind('/');
        const std::string leaf = sl == std::string::npos ? f : f.substr(sl + 1);
        if (leaf == "meta.json" && (meta.empty() || f.size() < meta.size())) meta = f;
        if (leaf.size() > 3 && leaf.compare(leaf.size() - 3, 3, ".so") == 0) { sos++; lone_so = f; }
    }
    Driver d;
    if (!meta.empty()) {
        base = meta.substr(0, meta.size() - strlen("meta.json"));
        size_t len = 0;
        void* p = mz_zip_reader_extract_file_to_heap(&za, meta.c_str(), &len, 0);
        if (!p) { err = "its meta.json could not be read"; return false; }
        const std::string t(static_cast<const char*>(p), len);
        mz_free(p);
        d.name = json_string(t, "name");
        d.version = json_string(t, "driverVersion");
        if (d.version.empty()) d.version = json_string(t, "packageVersion");
        d.library = json_string(t, "libraryName");
        if (d.library.empty()) { err = "its meta.json names no library (libraryName)"; return false; }
        if (d.name.empty()) d.name = d.library;
    } else if (sos == 1) {
        const size_t sl = lone_so.rfind('/');
        base = sl == std::string::npos ? "" : lone_so.substr(0, sl + 1);
        d.library = lone_so.substr(base.size());
        d.name = d.library.substr(0, d.library.size() - 3);
    } else {
        err = sos ? "more than one library and no meta.json: which one is the driver?" : "no driver in it (no meta.json, no .so)";
        return false;
    }
    if (d.library.find("..") != std::string::npos || d.library[0] == '/') { err = "its library's name is not a plain file name"; return false; }
    d.dir = folder_name(d.label());
    std::error_code ec;
    const fs::path dest = fs::path(root) / d.dir, part = fs::path(root) / (d.dir + ".part");
    fs::create_directories(root, ec);
    fs::remove_all(part, ec);
    fs::create_directories(part, ec);
    if (ec) { err = "could not make " + part.string(); return false; }
    for (int i = 0; i < n; i++) {
        if (mz_zip_reader_is_file_a_directory(&za, mz_uint(i))) continue;
        const std::string f = name_of(i);
        if (f.compare(0, base.size(), base) != 0) continue;
        const std::string rel = f.substr(base.size());
        if (rel.empty() || rel[0] == '/' || rel.find("..") != std::string::npos || rel.find('\\') != std::string::npos) continue;
        const fs::path to = part / rel;
        fs::create_directories(to.parent_path(), ec);
        if (!mz_zip_reader_extract_to_file(&za, mz_uint(i), to.string().c_str(), 0)) {
            err = "could not unpack " + rel;
            fs::remove_all(part, ec);
            return false;
        }
    }
    if (meta.empty()) {   // ours, so list() reads every driver the same way
        std::ofstream m(part / "meta.json", std::ios::binary);
        m << "{\n  \"name\": \"" << json_escape(d.name) << "\",\n  \"libraryName\": \"" << json_escape(d.library) << "\"\n}\n";
    }
    if (!fs::is_regular_file(part / d.library, ec)) {
        err = "the library " + d.library + " is not in the zip";
        fs::remove_all(part, ec);
        return false;
    }
    fs::remove_all(dest, ec);
    fs::rename(part, dest, ec);
    if (ec) { err = "could not move it into " + dest.string(); fs::remove_all(part, ec); return false; }
    out = d;
    return true;
}

bool remove(const std::string& root, const std::string& dir) {
    if (dir.empty() || dir.find('/') != std::string::npos || dir.find("..") != std::string::npos) return false;
    std::error_code ec;
    fs::remove_all(fs::path(root) / dir, ec);
    return !ec;
}

#ifndef _WIN32
void* open_library(const std::string& path, std::string& err) {
    void* h = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!h) { const char* e = dlerror(); err = e ? e : "dlopen failed"; return nullptr; }
    void* g = dlsym(h, "vk_icdGetInstanceProcAddr");
    if (!g) g = dlsym(h, "vkGetInstanceProcAddr");
    if (g) return g;
    // an Android driver is a HAL module: its "HMI" symbol, device "vk0" opened, the
    // device's GetInstanceProcAddr. The layouts are Android's hardware.h / hwvulkan.h
    // (64-bit), written out here
    struct Module;
    struct Device { uint32_t tag, version; Module* module; uint64_t reserved[12]; int (*close)(Device*); };
    struct Methods { int (*open)(const Module*, const char*, Device**); };
    struct Module { uint32_t tag; uint16_t module_api, hal_api; const char *id, *name, *author; Methods* methods; void* dso; uint64_t reserved[25]; };
    struct VkDev { Device common; void* enumerate_exts; void* create_instance; void* get_instance_proc_addr; };
    static_assert(sizeof(void*) == 8, "the HAL layouts above are 64-bit");
    auto* m = static_cast<Module*>(dlsym(h, "HMI"));
    Device* dev = nullptr;
    if (m && m->methods && m->methods->open && m->methods->open(m, "vk0", &dev) == 0 && dev)
        g = reinterpret_cast<VkDev*>(dev)->get_instance_proc_addr;
    if (!g) err = m ? "its HAL module did not open a Vulkan device" : "no vk_icdGetInstanceProcAddr, vkGetInstanceProcAddr or HAL module";
    return g;
}
#endif

#ifdef __ANDROID__
void* open(const std::string& root, const Driver& d, bool direct, const std::string& hook_dir, const std::string& tmp_dir, std::string& err) {
    const std::string dir = root + "/" + d.dir + "/";   // libadrenotools adds the library's name to it
    std::string why;
    if (!direct) {
        std::string hooks = hook_dir;
        if (!hooks.empty() && hooks.back() != '/') hooks += '/';
        void* h = adrenotools_open_libvulkan(RTLD_NOW, ADRENOTOOLS_DRIVER_CUSTOM, tmp_dir.c_str(), hooks.c_str(),
                                             dir.c_str(), d.library.c_str(), nullptr, nullptr);
        void* gipa = h ? dlsym(h, "vkGetInstanceProcAddr") : nullptr;
        if (gipa) return gipa;
        why = h ? "libadrenotools: no vkGetInstanceProcAddr; " : "libadrenotools could not open it; ";
        printf("GPU driver: %sopening it directly\n", why.c_str());
    }
    void* gipa = open_library(dir + d.library, err);
    if (!gipa) err = why + "directly: " + err;
    return gipa;
}

bool probe(void* gipa_v, std::string& gpu_name, std::string& err) {
    auto gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(gipa_v);
    auto create = reinterpret_cast<PFN_vkCreateInstance>(gipa(nullptr, "vkCreateInstance"));
    if (!create) { err = "no vkCreateInstance"; return false; }
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = plat::app_name().c_str();
    app.apiVersion = VK_API_VERSION_1_1;
    VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ici.pApplicationInfo = &app;
    VkInstance inst = VK_NULL_HANDLE;
    if (VkResult r = create(&ici, nullptr, &inst); r != VK_SUCCESS) { err = "no Vulkan instance (" + std::to_string(int(r)) + ")"; return false; }
    auto destroy = reinterpret_cast<PFN_vkDestroyInstance>(gipa(inst, "vkDestroyInstance"));
    auto enumerate = reinterpret_cast<PFN_vkEnumeratePhysicalDevices>(gipa(inst, "vkEnumeratePhysicalDevices"));
    auto props_of = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties>(gipa(inst, "vkGetPhysicalDeviceProperties"));
    bool ok = false;
    if (enumerate && props_of) {
        uint32_t n = 0;
        enumerate(inst, &n, nullptr);
        std::vector<VkPhysicalDevice> devs(n);
        if (n) enumerate(inst, &n, devs.data());
        for (VkPhysicalDevice p : devs) {
            VkPhysicalDeviceProperties pr;
            props_of(p, &pr);
            if (pr.apiVersion >= VK_API_VERSION_1_1) { gpu_name = pr.deviceName; ok = true; break; }
        }
        if (!ok) err = n ? "no Vulkan 1.1 GPU" : "no GPU found";
    } else err = "no vkEnumeratePhysicalDevices";
    if (destroy) destroy(inst, nullptr);
    return ok;
}
#endif

} // namespace plat::gpu_driver
