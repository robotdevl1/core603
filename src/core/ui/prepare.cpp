#include "prepare.h"
#include "../platform/threads.h"
#include "game_font.h"
#include "title_picture.h"
#include "../tools/image.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <thread>

namespace ui {

namespace {
bool file_there(const std::string& p) {
    FILE* f = fopen(p.c_str(), "rb");
    if (f) fclose(f);
    return f != nullptr;
}
void mark_failed(const std::string& p) {
    if (FILE* f = fopen(p.c_str(), "wb")) fclose(f);
}
std::string state_text(int st, float p) {
    switch (st) {
    case Preparer::WAITING: return "Waiting";
    case Preparer::MAKING: return p < 0 ? std::string("Making") : std::to_string(int(p * 100.0f + 0.5f)) + "%";
    case Preparer::DONE: return "Done";
    default: return "Failed";
    }
}
}

bool Preparer::logo_missing(const std::string& set) const {
    if (!logo_frame(set)) return false;
    const std::string d = root_ + "/" + set;
    if (!logo_current(d, set)) return true;
    // the arcade look's pieces, made on the same run (once: a failed one is not tried again)
    if (has_game_font(set) && !file_there(game_font_path(d)) && !file_there(d + "/font.failed")) return true;
    return title_frame(set) && !title_scene_current(title_scene_path(d)) && !file_there(d + "/title.failed");
}

bool Preparer::missing(const std::string& when) const {
    for (const PrepareJob& k : kinds_) if (k.when == when && k.needed()) return true;
    for (const Group& g : groups_) if (g.g.when == when && g.g.missing()) return true;
    return false;
}

Preparer::Job* Preparer::job(const std::string& key, const std::string& name) {
    for (auto& j : jobs_) if (j->key == key) return nullptr;
    jobs_.push_back(std::make_unique<Job>());
    Job* j = jobs_.back().get();
    j->key = key;
    j->name = name;
    return j;
}

void Preparer::add_when(const std::string& when) {
    for (const PrepareJob& k : kinds_) {
        if (k.when != when || !k.needed()) continue;
        if (Job* j = job(k.key, k.name))
            std::thread([this, j, k]() {   // (a copy: the kinds may grow)
                plat::name_thread(k.thread.c_str());
                wait_first();
                j->state = MAKING;
                std::string e;
                const bool ok = k.run(e, [j](float p) { j->progress = p; });
                j->progress = 1;
                j->state = ok ? DONE : FAILED;
            }).detach();
    }
    for (Group& g : groups_) {
        if (g.g.when != when || g.shown) continue;
        g.shown = g.g.show();   // rows only when some are made now
        g.g.start();
    }
}

void Preparer::add(const std::vector<std::string>& sets, const std::vector<std::string>& tags) {
    std::lock_guard<std::mutex> l(m_);
    for (const std::string& set : sets) {
        if (std::find(source_sets.begin(), source_sets.end(), set) == source_sets.end() && logo_missing(set))
            if (Job* j = job("logo " + set, title(set) + ": its logo, from the title screen"))
                std::thread([this, j, set]() { plat::name_thread("logo maker"); if (set != first) wait_first(); run_logo(j, set); }).detach();
        add_when(set);
    }
    for (const std::string& t : tags) add_when(t);
}

void Preparer::wait_first() {
    for (;;) {
        {
            std::lock_guard<std::mutex> l(m_);
            Job* f = nullptr;
            for (auto& j : jobs_) if (j->key == "logo " + first) f = j.get();
            if (!f || f->pieces_done || f->state == DONE || f->state == FAILED) return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
}

void Preparer::run_logo(Job* j, std::string set) {
    j->state = MAKING;
    auto lg = std::make_shared<Logo>();
    lg->set = set;
    std::string e;
    // the font and the title picture need no GPU: written here as soon as the
    // run has them (~frame 2000), the logo later
    const std::string d = root_ + "/" + set;
    auto pieces = [&](LogoSource& src) {
        if (has_game_font(set)) {
            const std::string p = game_font_path(d);
            if (!src.font.empty() && save_game_font(d, src.font)) printf("font: %s\n", p.c_str());
            else { fprintf(stderr, "font: not made for %s\n", set.c_str()); mark_failed(d + "/font.failed"); }
        }
        if (title_frame(set)) {
            std::string te;
            if (src.title && save_title_scene(title_scene_path(d), *src.title, src.title_sheet0, src.title_sheet1, te))
                printf("title picture: %s\n", title_scene_path(d).c_str());
            else { fprintf(stderr, "title picture: %s: %s\n", set.c_str(), src.title ? te.c_str() : "its frame was not drawn"); mark_failed(d + "/title.failed"); }
            src.title.reset();
            src.title_sheet0 = {}; src.title_sheet1 = {};
        }
        std::lock_guard<std::mutex> l(m_);
        pieces_.push_back(set);
        j->pieces_done = true;
    };
    auto frame = [&](uint64_t f, uint64_t at) {
        j->progress = float(f) / float(at);
        j->pieces_progress = std::min(1.0f, float(f) / float(std::max({GAME_FONT_FRAME, title_frame(set), arcade_look(set).font_cut ? arcade_look(set).font_last : uint64_t(0)})));
    };
    if (!run_to_logo(logo_board, d, lg->src, e, pieces, frame)) {
        fprintf(stderr, "logo: %s\n", e.c_str());
        j->state = FAILED;
        return;
    }
    printf("logo: %s's title reached\n", set.c_str());
    lg->made_extras = true;
    std::lock_guard<std::mutex> l(m_);
    logos_.push_back(lg);
}

std::string Preparer::take_pieces() {
    std::lock_guard<std::mutex> l(m_);
    if (pieces_.empty()) return {};
    std::string s = pieces_.front();
    pieces_.erase(pieces_.begin());
    return s;
}

std::shared_ptr<Preparer::Logo> Preparer::take_logo() {
    std::lock_guard<std::mutex> l(m_);
    if (logos_.empty()) return nullptr;
    auto lg = logos_.front();
    logos_.erase(logos_.begin());
    return lg;
}

void Preparer::logo_written(const std::string& set, bool ok) {
    std::lock_guard<std::mutex> l(m_);
    for (auto& j : jobs_)
        if (j->key == "logo " + set) { j->progress = 1; j->state = ok ? DONE : FAILED; }
}

std::vector<Preparer::Row> Preparer::rows() {
    std::vector<Row> v;
    std::lock_guard<std::mutex> l(m_);
    for (auto& j : jobs_) {
        const int st = j->state;
        v.push_back({j->name, state_text(st, j->progress), st == DONE || st == FAILED});
    }
    for (const Group& g : groups_)
        if (g.shown)
            for (int n = 0, c = g.g.count(); n < c; n++) {
                std::string name;
                int st = WAITING;
                float p = 0;
                g.g.row(n, name, st, p);
                v.push_back({name, state_text(st, p), st == DONE || st == FAILED});
            }
    return v;
}

std::vector<std::string> Preparer::logos_making() {
    std::vector<std::string> v;
    std::lock_guard<std::mutex> l(m_);
    for (auto& j : jobs_)
        if (j->key.rfind("logo ", 0) == 0 && j->state != DONE && j->state != FAILED
            && std::find(pieces_.begin(), pieces_.end(), j->key.substr(5)) == pieces_.end() && !j->pieces_done) v.push_back(j->key.substr(5));
    return v;
}

float Preparer::pieces_progress(const std::string& set) {
    std::lock_guard<std::mutex> l(m_);
    for (auto& j : jobs_) if (j->key == "logo " + set) return j->pieces_done ? 1.0f : float(j->pieces_progress);
    return 0;
}

int Preparer::count() { return int(rows().size()); }

int Preparer::done_count() {
    int k = 0;
    for (const Row& r : rows()) k += r.done;
    return k;
}

bool Preparer::busy() { return done_count() < count(); }

std::string Preparer::making() {
    std::string s;
    std::lock_guard<std::mutex> l(m_);
    for (auto& j : jobs_)
        if (j->state == MAKING) s += (s.empty() ? "" : "; ") + j->name;
    return s;
}

float Preparer::progress() {
    float sum = 0;
    int k = 0;
    {
        std::lock_guard<std::mutex> l(m_);
        for (auto& j : jobs_) { const int st = j->state; sum += st == DONE || st == FAILED ? 1.0f : st == MAKING ? std::max(float(j->progress), 0.3f) : 0.0f; k++; }
    }
    for (const Group& g : groups_)
        if (g.shown)
            for (int n = 0, c = g.g.count(); n < c; n++, k++) {
                std::string name;
                int st = WAITING;
                float p = 0;
                g.g.row(n, name, st, p);
                sum += st == DONE || st == FAILED ? 1.0f : st == MAKING ? p : 0.0f;
            }
    return k ? sum / float(k) : 1.0f;
}

} // namespace ui
