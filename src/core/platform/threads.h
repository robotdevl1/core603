#pragma once
// Threads and the machine's load on Linux and Windows, for the state dump
// (F10 in the window, TECHNICAL 9 "The state dump"): our threads named, each
// thread's CPU time, the process's, and a few lines about the machine.
#include <cstdint>
#include <string>
#include <vector>

namespace plat {
// this thread's name, as tools (top -H, the dump) show it (15 characters at most on Linux)
void name_thread(const char* name);
// keep this thread on these cores (Linux / Android; false where not done, Windows)
bool pin_thread(const std::vector<int>& cpus);
// a list of cores "4,5-7" (an M3_*_CPU switch); empty when none or not readable
std::vector<int> parse_cpus(const char* s);

struct ThreadTime {
    long id = 0;
    std::string name;
    char state = '?';      // Linux: R running, S sleeping, D waiting on the disk...
    int cpu = -1;          // the core it last ran on
    double cpu_s = 0;      // user + system seconds so far
    std::string wchan;     // Linux: where in the kernel it waits (often empty)
};
// every thread of this process (Linux: /proc/self/task); empty where not known (Windows)
std::vector<ThreadTime> thread_times();
// the process's CPU seconds (user + system) so far
double process_cpu_s();
// a few lines about the machine now: load, memory, the cores' clocks, temperatures (Linux; Windows: the basics)
std::string machine_report();
// the process's memory now (--mem-every, the dump's history): cheap enough
// once a second, never per frame in a hot path. Linux: RSS from /proc and
// glibc's heap figures (all arenas); Windows: the working set alone (heap -1)
struct MemUse {
    int64_t rss = 0;          // resident bytes
    int64_t heap_used = -1;   // malloc'd and not freed (glibc uordblks + hblkhd)
    int64_t heap_free = -1;   // free inside the heap's arenas, not given back (fordblks)
    int64_t heap_mmap = -1;   // the large blocks malloc mapped on their own (hblkhd)
};
MemUse mem_use();
// the machine's physical memory in bytes (0 where not known)
int64_t physical_memory();
} // namespace plat
