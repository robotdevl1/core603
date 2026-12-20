// The state dump (state_dump.h).
#include "state_dump.h"
#include "../platform/fs.h"
#include "../platform/threads.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <map>
#include <thread>
#include <vector>

namespace ui {

void StateDump::add(const Second& s) {
    std::lock_guard<std::mutex> l(mu_);
    rows_.push_back(s);
    while (rows_.size() > KEEP) rows_.pop_front();
}

std::string StateDump::stamp() {
    char t[32];
    const time_t now = time(nullptr);
    strftime(t, sizeof t, "%Y-%m-%d %H:%M:%S", localtime(&now));
    return t;
}

std::string StateDump::make_folder(const std::string& save) {
    const std::string top = save + "/dumps";
    plat::make_dir(top);
    char t[32];
    const time_t now = time(nullptr);
    strftime(t, sizeof t, "%Y%m%d-%H%M%S", localtime(&now));
    std::string dir = top + "/" + t;
    for (int i = 2; !plat::make_dir(dir); i++) {   // two in the same second: -2, -3...
        if (i > 9) return {};
        dir = top + "/" + t + "-" + std::to_string(i);
    }
    return dir;
}

void StateDump::write_history(const std::string& dir) const {
    FILE* f = fopen((dir + "/history.csv").c_str(), "w");
    if (!f) return;
    fprintf(f, "t_s,board_fps,pictures_fps,board_ms,scene_ms,tiles_ms,renderer_ms,process_cpu_pct,frame,late_frames,ui_mode,game_mode,course,special,pack_making,rss_mb,heap_mb\n");
    std::lock_guard<std::mutex> l(mu_);
    for (const Second& s : rows_)
        fprintf(f, "%.1f,%.1f,%.1f,%.2f,%.2f,%.2f,%.2f,%.0f,%llu,%llu,%d,%02x,%d,%d,%d,%.1f,%.1f\n", s.t, s.board_fps, s.pictures_fps,
                s.board_ms, s.scene_ms, s.tiles_ms, s.gpu_ms, s.cpu_pct, (unsigned long long)s.frame, (unsigned long long)s.late,
                s.ui_mode, s.game_mode & 0xff, s.course, s.special, s.making ? 1 : 0, s.rss_mb, s.heap_mb);
    fclose(f);
}

bool StateDump::copy_file(const std::string& from, const std::string& to) {
    FILE* a = fopen(from.c_str(), "rb");
    if (!a) return false;
    FILE* b = fopen(to.c_str(), "wb");
    if (!b) { fclose(a); return false; }
    char buf[65536];
    for (size_t n; (n = fread(buf, 1, sizeof buf, a)) > 0;) fwrite(buf, 1, n, b);
    fclose(a);
    fclose(b);
    return true;
}

void StateDump::sample_threads(const std::string& dir, double seconds) {
    std::thread([dir, seconds]() {
        plat::name_thread("state dump");
        const std::string machine_before = plat::machine_report();
        const auto a = plat::thread_times();
        const double pa = plat::process_cpu_s();
        const auto ta = std::chrono::steady_clock::now();
        std::this_thread::sleep_for(std::chrono::duration<double>(seconds));
        const auto b = plat::thread_times();
        const double pb = plat::process_cpu_s();
        const double wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - ta).count();
        FILE* f = fopen((dir + "/threads.txt").c_str(), "w");
        if (!f) return;
        fprintf(f, "threads' CPU over %.1f s from the key (100%% = one core); process %.0f%%\n\n", wall, (pb - pa) / wall * 100);
        if (b.empty()) fprintf(f, "(no thread times on this system)\n");
        std::map<long, double> before;
        for (const auto& t : a) before[t.id] = t.cpu_s;
        struct Row { double pct; plat::ThreadTime t; };
        std::vector<Row> rows;
        for (const auto& t : b) {
            auto it = before.find(t.id);
            rows.push_back({(t.cpu_s - (it == before.end() ? 0 : it->second)) / wall * 100, t});
        }
        std::sort(rows.begin(), rows.end(), [](const Row& x, const Row& y) { return x.pct > y.pct; });
        fprintf(f, "%6s %8s  %-16s %5s %4s %10s  %s\n", "cpu%", "id", "name", "state", "core", "total s", "waits in");
        for (const Row& r : rows)
            fprintf(f, "%6.1f %8ld  %-16s %5c %4d %10.1f  %s\n", r.pct, r.t.id, r.t.name.c_str(), r.t.state, r.t.cpu, r.t.cpu_s, r.t.wchan.c_str());
        fprintf(f, "\nthe machine at the key:\n%s\nthe machine %.1f s later:\n%s", machine_before.c_str(), wall, plat::machine_report().c_str());
        fclose(f);
    }).detach();
}

} // namespace ui
