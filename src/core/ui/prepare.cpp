#include "prepare.h"
#include "../platform/threads.h"
#include "../../games/scud/course_pictures.h"
#include "game_font.h"
#include "title_picture.h"
#include "../tools/image.h"
#include "../../games/daytona/dome.h"
#include "../../games/scud/scenery_packs.h"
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
const char* const COURSE_NAMES[5] = {"Beginner Day", "Medium", "Beginner Night", "Expert", "Super Beginner"};   // Scud's course index
std::string game_title(const std::string& set) {
    return set == "dayto2pe" ? "Daytona USA 2" : set == "scudplus" ? "Scud Race Plus" : set;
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

bool Preparer::scud_missing() const {
    if (!course_pictures_made(root_ + "/scudplus")) return true;
    for (int n = 0; n < m3::SceneryPacks::COURSES; n++)
        if (packs_.state(n) != m3::SceneryPacks::FAILED && !m3::DomePack::current(m3::scud_scenery_path(n))) return true;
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

void Preparer::add(const std::vector<std::string>& sets, bool scud) {
    std::lock_guard<std::mutex> l(m_);
    for (const std::string& set : sets) {
        if (set == dome_set) {
            if (dome_load && !m3::DomePack::current(m3::dome_pack_path()))
                if (Job* j = job("dome", "Battle on the Edge's dome (Beginner's other scenery)"))
                    std::thread([this, j]() { plat::name_thread("dome maker"); wait_first(); run_dome(j); }).detach();
            continue;
        }
        if (logo_missing(set))
            if (Job* j = job("logo " + set, game_title(set) + ": its logo, from the title screen"))
                std::thread([this, j, set]() { plat::name_thread("logo maker"); if (set != first) wait_first(); run_logo(j, set); }).detach();
    }
    if (scud && !scud_) {
        const std::string d = root_ + "/scudplus";
        if (!course_pictures_made(d))
            if (Job* j = job("pictures", "Scud Race: the course pictures"))
                std::thread([this, j, d]() {
                    plat::name_thread("course pictures");
                    wait_first();
                    j->state = MAKING;
                    std::string e;
                    const bool ok = write_course_pictures(d, d, e);
                    if (!ok) fprintf(stderr, "course pictures: %s\n", e.c_str());
                    else { printf("course pictures: made\n"); pictures_new = true; }
                    j->progress = 1;
                    j->state = ok ? DONE : FAILED;
                }).detach();
        bool any = false;
        for (int n = 0; n < m3::SceneryPacks::COURSES; n++)
            any |= !m3::DomePack::current(m3::scud_scenery_path(n));
        scud_ = any;   // rows for the packs only when some are made now
        packs_.make_missing();
    }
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
            if (!src.font.empty() && write_png(p.c_str(), src.font.data(), GAME_FONT_W, GAME_FONT_H, true)) printf("font: %s\n", p.c_str());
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
        j->pieces_progress = std::min(1.0f, float(f) / float(std::max<uint64_t>(GAME_FONT_FRAME, title_frame(set))));
    };
    if (!run_to_logo(d, lg->src, e, pieces, frame)) {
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

void Preparer::run_dome(Job* j) {
    j->state = MAKING;
    std::string e;
    printf("the dome: making it (about a minute, once)\n");
    const bool ok = m3::make_dome_pack(root_ + "/" + dome_set, m3::dome_pack_path(), e, [j](float p) { j->progress = p; })
                 && dome_load(e);
    if (!ok) { fprintf(stderr, "the dome: %s\n", e.c_str()); j->state = FAILED; return; }
    printf("the dome: ready\n");
    if (dome_ready) dome_ready();
    j->progress = 1;
    j->state = DONE;
}

std::vector<Preparer::Row> Preparer::rows() {
    std::vector<Row> v;
    std::lock_guard<std::mutex> l(m_);
    for (auto& j : jobs_) {
        const int st = j->state;
        v.push_back({j->name, state_text(st, j->progress), st == DONE || st == FAILED});
    }
    if (scud_)
        for (int n = 0; n < m3::SceneryPacks::COURSES; n++) {
            const auto st = packs_.state(n);
            const int s = st == m3::SceneryPacks::MAKING ? MAKING : st == m3::SceneryPacks::MADE ? DONE
                        : st == m3::SceneryPacks::FAILED ? FAILED : WAITING;
            v.push_back({std::string("Scud Race: ") + COURSE_NAMES[n] + "'s scenery", state_text(s, packs_.progress(n)), s == DONE || s == FAILED});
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
    if (scud_)
        for (int n = 0; n < m3::SceneryPacks::COURSES; n++, k++) {
            const auto st = packs_.state(n);
            sum += st == m3::SceneryPacks::MADE || st == m3::SceneryPacks::FAILED ? 1.0f : st == m3::SceneryPacks::MAKING ? packs_.progress(n) : 0.0f;
        }
    return k ? sum / float(k) : 1.0f;
}

} // namespace ui
