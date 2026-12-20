#pragma once
// The state dump (F10 in the window; TECHNICAL 9 "The state dump"): when
// play turns slow on the player's machine, one key writes a folder
// <save>/dumps/<date-time>/ of what was going on, for the developer:
// the last ten minutes second by second (history.csv), each thread's CPU
// over the next seconds and the machine's clocks and temperatures
// (threads.txt), the picture, the settings and the slow-play log (main.cpp),
// and the game thread's part (game.txt: where its time goes over 5 s, the
// main CPU's busiest places, the recompiler's counts; ram.bin).
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>

namespace ui {

class StateDump {
public:
    struct Second {         // one second of the window
        double t = 0;       // seconds since start
        double board_fps = 0, pictures_fps = 0;
        double board_ms = 0, scene_ms = 0;   // the game thread's, a frame
        double tiles_ms = 0, gpu_ms = 0;     // the picture thread's, a picture
        double cpu_pct = 0;                  // the process's CPU (100 = one core)
        uint64_t frame = 0, late = 0;        // the board's frame; its frames run late this second
        int ui_mode = 0, game_mode = -1, course = -1, special = -1;
        bool making = false;                 // a Scud pack being made
        double rss_mb = 0, heap_mb = -1;     // the process's resident memory; malloc's in use (-1: not known)
    };
    void add(const Second& s);
    // a new folder <save>/dumps/<date-time>; empty if it could not be made
    static std::string make_folder(const std::string& save);
    void write_history(const std::string& dir) const;   // history.csv
    // on a thread of its own: each thread's CPU over `seconds`, then the
    // machine's state, into dir/threads.txt
    static void sample_threads(const std::string& dir, double seconds);
    static bool copy_file(const std::string& from, const std::string& to);
    static std::string stamp();   // the date and time, for the reports

private:
    mutable std::mutex mu_;
    std::deque<Second> rows_;
    static constexpr size_t KEEP = 600;   // ten minutes
};

} // namespace ui
