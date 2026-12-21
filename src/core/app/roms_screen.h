#pragma once
// The ROMs screen's import (TECHNICAL 16): on its own thread from roms/ and
// the zips chosen in a file dialog or dropped on the window; Android's
// picker's content:// zips copied into roms/ first (ZipCopy).
// The app shell's (core); moved from main.cpp (core split step 6a). Our code (MIT).
#include "core/app/zip_copy.h"
#include "core/board/romset_import.h"
#include "core/ui/frontend.h"
#include <SDL3/SDL.h>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace app {

class RomsImport {
public:
    // the game's words for a set on the screen: its row's title; the hint after
    // "N chips missing" (Scud's: " (scud.zip?)")
    struct Names {
        std::function<std::string(const std::string& set)> title;
        std::function<std::string(const std::string& set)> missing_hint;
    };
    RomsImport(ui::FrontEnd& fe, std::string data_root, Names names)
        : fe(fe), data_root(std::move(data_root)), names(std::move(names)) {}
    // roms/ and the chosen zips first, then the folders other programs keep
    // arcade zips in (EmuDeck's roms/model3, MAME's roms...), by name only
    void start();
    // the file dialog (its answer comes on another thread)
    void choose(SDL_Window* win);
    // a file dropped on the window, or a test's (M3_ROMS_DROP)
    void drop(const std::string& path) { std::lock_guard<std::mutex> l(mu); chosen.push_back(path); }
    // the screen's rows (fe.roms); true when sets were just made
    bool update();
    bool busy() const { return job.busy(); }
private:
    void add(const std::string& path);
    ui::FrontEnd& fe;
    const std::string data_root;
    Names names;
    m3::roms::Job job;
    std::vector<std::string> paths = {"roms"};
    std::mutex mu;                         // the file dialog's answer comes on another thread
    std::vector<std::string> chosen;
    std::string news;                      // the last import's outcome, shown on the screen
    bool again = false;                    // files added while an import ran: look again after it
    ZipCopy zip_copy;                      // Android: the picker's content:// zips copied into roms/ first
};

} // namespace app
