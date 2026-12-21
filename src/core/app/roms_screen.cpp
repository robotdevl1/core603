// The ROMs screen's import (roms_screen.h). Moved from main.cpp (core split
// step 6a). Our code (MIT).
#include "core/app/roms_screen.h"
#include <algorithm>
#include <cstdlib>

namespace app {

void RomsImport::start() {
    std::vector<std::string> common = m3::roms::common_folders();
    if (job.start(paths, data_root, common)) {
        news.clear();
        const char* h = getenv("HOME");
        if (!h) h = getenv("USERPROFILE");
        const std::string home = h && *h ? h : "\x01";
        fe.roms.elsewhere.clear();
        for (auto& c : common) fe.roms.elsewhere.push_back(c.compare(0, home.size(), home) == 0 ? "~" + c.substr(home.size()) : c);
    }
}

void RomsImport::add(const std::string& path) {
    if (std::find(paths.begin(), paths.end(), path) == paths.end()) paths.push_back(path);
}

void RomsImport::choose(SDL_Window* win) {
    static const SDL_DialogFileFilter zips[] = {{"Zip files", "zip"}};
    struct Ctx { std::mutex* mu; std::vector<std::string>* out; };
    static Ctx ctx;
    ctx = {&mu, &chosen};
    SDL_ShowOpenFileDialog([](void* u, const char* const* files, int) {
        if (!files) return;
        Ctx* c = static_cast<Ctx*>(u);
        std::lock_guard<std::mutex> l(*c->mu);
        for (; *files; files++) c->out->push_back(*files);
    }, &ctx, win, zips, 1, nullptr, true);
}

bool RomsImport::update() {
    {
        std::lock_guard<std::mutex> l(mu);
        if (!chosen.empty()) {
            std::vector<std::string> uris;
            for (auto& p : chosen) { if (ZipCopy::needs(p)) uris.push_back(p); else add(p); }
            chosen.clear();
            if (uris.empty()) start();
            else if (!zip_copy.start(uris, "roms")) news = "Still copying: choose them again when it is done.";
        }
    }
    {   // zips from Android's file picker copied: imported as files
        std::vector<std::string> files;
        std::string e;
        if (zip_copy.finished(files, e)) {
            again = !files.empty();   // in roms/, which every import looks in
            if (!e.empty()) news = "Not copied: " + e;
        }
    }
    std::vector<std::string> wrote;
    std::string e;
    bool fresh = job.finished(wrote, e);
    if (fresh) {
#ifdef __ANDROID__
        // the picker's copies kept only while a game still waits for another zip
        bool waiting = false;
        for (auto& st : job.last_scan()) waiting |= !m3::roms::made(data_root, st.set) && st.own && !st.complete();
        if (!waiting && !again && !zip_copy.busy()) zip_copy.remove_copies("roms");
#endif
        if (!e.empty()) news = "Not made: " + e;
        else if (!wrote.empty()) { news = "Made: "; for (size_t i = 0; i < wrote.size(); i++) news += (i ? ", " : "") + m3::roms::description(wrote[i]); }
        else news = "Nothing new in these zips.";
    }
    if (again && !job.busy()) { again = false; start(); }   // after the one running
    ui::RomsView& v = fe.roms;
    v.games.clear();
    auto scan = job.last_scan();
    for (const std::string& set : m3::roms::known_sets()) {
        ui::RomsView::Game g;
        g.title = names.title(set);
        g.ready = m3::roms::made(data_root, set);
        if (g.ready) g.state = "Ready";
        else {
            g.state = "Not found";
            for (auto& st : scan)
                if (st.set == set && (st.complete() || st.own))
                    g.state = st.complete() ? "Found" : std::to_string(st.total - st.have) + " chips missing" + names.missing_hint(set);
        }
        v.games.push_back(g);
    }
    v.busy = job.busy() || zip_copy.busy();
    v.status = zip_copy.busy() ? "Copying the zips from the phone\xe2\x80\xa6 " + std::to_string(zip_copy.megabytes()) + " MB"
             : v.busy ? job.doing() : news;
    return fresh && !wrote.empty();
}

} // namespace app
