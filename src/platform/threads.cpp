// Threads and the machine's load (threads.h).
#include "threads.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#else
#include <malloc.h>
#include <dirent.h>
#include <pthread.h>
#include <sched.h>
#include <sys/resource.h>
#include <unistd.h>
#endif

namespace plat {

#ifdef _WIN32

void name_thread(const char* name) {
    // SetThreadDescription (Windows 10 1607+), looked up: older systems and MinGW's headers may lack it
    using Fn = HRESULT(WINAPI*)(HANDLE, PCWSTR);
    static Fn fn = reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleA("kernel32.dll"), "SetThreadDescription")));
    if (!fn) return;
    wchar_t w[64];
    MultiByteToWideChar(CP_UTF8, 0, name, -1, w, 64);
    fn(GetCurrentThread(), w);
}

bool pin_thread(const std::vector<int>&) { return false; }

std::vector<ThreadTime> thread_times() { return {}; }

MemUse mem_use() {
    MemUse m;
    PROCESS_MEMORY_COUNTERS c{};
    c.cb = sizeof c;
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), &c, sizeof c)) m.rss = int64_t(c.WorkingSetSize);
    return m;
}

double process_cpu_s() {
    FILETIME c, e, k, u;
    if (!GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u)) return 0;
    auto s = [](const FILETIME& f) { return double((uint64_t(f.dwHighDateTime) << 32) | f.dwLowDateTime) * 1e-7; };
    return s(k) + s(u);
}

std::string machine_report() {
    std::ostringstream o;
    MEMORYSTATUSEX m{};
    m.dwLength = sizeof m;
    if (GlobalMemoryStatusEx(&m))
        o << "memory: " << (m.ullAvailPhys >> 20) << " MB free of " << (m.ullTotalPhys >> 20) << " MB (" << m.dwMemoryLoad << "% used)\n";
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    o << "logical processors: " << si.dwNumberOfProcessors << "\n";
    return o.str();
}

#else

void name_thread(const char* name) {
    char n[16];
    snprintf(n, sizeof n, "%s", name);
    pthread_setname_np(pthread_self(), n);
}

bool pin_thread(const std::vector<int>& cpus) {
    cpu_set_t set;
    CPU_ZERO(&set);
    for (int c : cpus) if (c >= 0 && c < CPU_SETSIZE) CPU_SET(c, &set);
    return !cpus.empty() && sched_setaffinity(0, sizeof set, &set) == 0;   // 0: this thread
}

namespace {
std::string read_file(const std::string& p) {
    std::ifstream f(p);
    if (!f) return {};
    std::ostringstream s;
    s << f.rdbuf();
    return s.str();
}
std::string trim(std::string s) {
    while (!s.empty() && (s.back() == '\n' || s.back() == ' ')) s.pop_back();
    return s;
}
} // namespace

std::vector<ThreadTime> thread_times() {
    std::vector<ThreadTime> out;
    const double tick = double(sysconf(_SC_CLK_TCK));
    DIR* d = opendir("/proc/self/task");
    if (!d) return out;
    while (dirent* e = readdir(d)) {
        if (e->d_name[0] < '0' || e->d_name[0] > '9') continue;
        const std::string base = std::string("/proc/self/task/") + e->d_name;
        const std::string st = read_file(base + "/stat");
        const size_t open = st.find('('), close = st.rfind(')');
        if (open == std::string::npos || close == std::string::npos) continue;
        ThreadTime t;
        t.id = atol(e->d_name);
        t.name = st.substr(open + 1, close - open - 1);
        // after ") ": field 3 state, then 4.. ; utime 14, stime 15, processor 39
        std::istringstream f(st.substr(close + 2));
        std::vector<std::string> v;
        for (std::string w; f >> w;) v.push_back(w);
        if (v.size() > 36) {
            t.state = v[0][0];
            t.cpu_s = (atof(v[11].c_str()) + atof(v[12].c_str())) / tick;
            t.cpu = atoi(v[36].c_str());
        }
        t.wchan = trim(read_file(base + "/wchan"));
        if (t.wchan == "0") t.wchan.clear();
        out.push_back(t);
    }
    closedir(d);
    return out;
}

MemUse mem_use() {
    MemUse m;
    if (FILE* f = fopen("/proc/self/statm", "r")) {   // size resident ... in pages
        unsigned long long size = 0, res = 0;
        if (fscanf(f, "%llu %llu", &size, &res) == 2) m.rss = int64_t(res) * sysconf(_SC_PAGESIZE);
        fclose(f);
    }
#ifdef __GLIBC__
    const struct mallinfo2 i = mallinfo2();
    m.heap_used = int64_t(i.uordblks + i.hblkhd);
    m.heap_free = int64_t(i.fordblks);
    m.heap_mmap = int64_t(i.hblkhd);
#endif
    return m;
}

double process_cpu_s() {
    rusage r{};
    getrusage(RUSAGE_SELF, &r);
    return double(r.ru_utime.tv_sec + r.ru_stime.tv_sec) + double(r.ru_utime.tv_usec + r.ru_stime.tv_usec) * 1e-6;
}

std::string machine_report() {
    std::ostringstream o;
    o << "load (1, 5, 15 min, running/threads): " << trim(read_file("/proc/loadavg")) << "\n";
    {   // memory
        std::istringstream m(read_file("/proc/meminfo"));
        for (std::string l; std::getline(m, l);)
            if (l.rfind("MemTotal", 0) == 0 || l.rfind("MemAvailable", 0) == 0 || l.rfind("SwapFree", 0) == 0) o << l << "\n";
        std::istringstream s(read_file("/proc/self/status"));
        for (std::string l; std::getline(s, l);)
            if (l.rfind("VmRSS", 0) == 0 || l.rfind("VmHWM", 0) == 0 || l.rfind("Threads", 0) == 0 ||
                l.rfind("voluntary_ctxt", 0) == 0 || l.rfind("nonvoluntary_ctxt", 0) == 0) o << "process " << l << "\n";
    }
    {   // the cores' clocks (MHz), their governor; the power profile
        o << "core clocks MHz (now/max):";
        for (int c = 0; c < 256; c++) {
            const std::string b = "/sys/devices/system/cpu/cpu" + std::to_string(c) + "/cpufreq/";
            const std::string cur = trim(read_file(b + "scaling_cur_freq"));
            if (cur.empty()) { if (c) break; continue; }
            o << " " << atol(cur.c_str()) / 1000 << "/" << atol(trim(read_file(b + "scaling_max_freq")).c_str()) / 1000;
        }
        o << "\ngovernor: " << trim(read_file("/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor"))
          << ", energy preference: " << trim(read_file("/sys/devices/system/cpu/cpu0/cpufreq/energy_performance_preference"))
          << ", platform profile: " << trim(read_file("/sys/firmware/acpi/platform_profile")) << "\n";
    }
    for (int h = 0; h < 32; h++) {   // temperatures (k10temp, amdgpu, nvme...)
        const std::string b = "/sys/class/hwmon/hwmon" + std::to_string(h) + "/";
        const std::string name = trim(read_file(b + "name"));
        if (name.empty()) continue;
        o << "hwmon " << name << ":";
        for (int i = 1; i < 10; i++) {
            const std::string t = trim(read_file(b + "temp" + std::to_string(i) + "_input"));
            if (t.empty()) continue;
            const std::string label = trim(read_file(b + "temp" + std::to_string(i) + "_label"));
            o << " " << (label.empty() ? "temp" + std::to_string(i) : label) << " " << atol(t.c_str()) / 1000 << " C";
        }
        const std::string p = trim(read_file(b + "power1_average"));
        if (!p.empty()) o << " power " << atol(p.c_str()) / 1000000 << " W";
        const std::string f = trim(read_file(b + "freq1_input"));
        if (!f.empty()) o << " gpu clock " << atol(f.c_str()) / 1000000 << " MHz";
        o << "\n";
    }
    for (int c = 0; c < 8; c++) {   // AMD's GPU: busy, its clock levels (the current one starred)
        const std::string b = "/sys/class/drm/card" + std::to_string(c) + "/device/";
        const std::string busy = trim(read_file(b + "gpu_busy_percent"));
        if (busy.empty()) continue;
        std::string sclk = read_file(b + "pp_dpm_sclk");
        for (char& ch : sclk) if (ch == '\n') ch = ';';
        o << "card" << c << ": gpu busy " << busy << "%, clocks " << sclk << " power level " << trim(read_file(b + "power_dpm_force_performance_level")) << "\n";
    }
    return o.str();
}

#endif

} // namespace plat

namespace plat {
std::vector<int> parse_cpus(const char* s) {
    std::vector<int> v;
    while (s && *s) {
        char* e;
        long a = strtol(s, &e, 10);
        if (e == s) return {};
        long b = a;
        if (*e == '-') { s = e + 1; b = strtol(s, &e, 10); if (e == s) return {}; }
        for (long c = a; c <= b && c < 1024; c++) v.push_back(int(c));
        s = *e == ',' ? e + 1 : e;
        if (*e && *e != ',') return {};
    }
    return v;
}
} // namespace plat

namespace plat {
int64_t physical_memory() {
#ifdef _WIN32
    MEMORYSTATUSEX m{};
    m.dwLength = sizeof(m);
    return GlobalMemoryStatusEx(&m) ? int64_t(m.ullTotalPhys) : 0;
#else
    const long pages = sysconf(_SC_PHYS_PAGES), size = sysconf(_SC_PAGE_SIZE);
    return pages > 0 && size > 0 ? int64_t(pages) * size : 0;
#endif
}
} // namespace plat
