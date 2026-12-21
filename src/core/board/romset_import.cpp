// The player's ROM zips -> data/<set>/ (romset_import.h). Ours, MIT; the
// layout is MAME 0.289's (ROMX_LOAD, ROM_COPY, model3.cpp's interleave_vroms;
// BSD-3-Clause, R. Belmont, Ville Linde and MAME's authors).
#include "romset_import.h"
#include "../platform/threads.h"
#include "../platform/fs.h"
#include <miniz.h>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <sys/stat.h>
#include <dirent.h>
#include <unistd.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <set>

namespace m3::roms {
namespace {

// ---- a small JSON value (romsets.json is ours: objects keep their order)
struct J {
    enum T { NUL, BOOL, NUM, STR, ARR, OBJ } t = NUL;
    bool b = false;
    long long n = 0;
    std::string s;
    std::vector<J> a;
    std::vector<std::pair<std::string, J>> o;
    const J& operator[](const std::string& k) const {
        static const J none{};
        for (auto& kv : o) if (kv.first == k) return kv.second;
        return none;
    }
};

struct Parser {
    const char* p; const char* e;
    void ws() { while (p < e && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')) p++; }
    bool lit(const char* w) { size_t n = strlen(w); if (size_t(e - p) >= n && !memcmp(p, w, n)) { p += n; return true; } return false; }
    std::string str() {
        std::string r;
        p++;   // "
        while (p < e && *p != '"') {
            if (*p == '\\' && p + 1 < e) { p++; r += *p == 'n' ? '\n' : *p == 't' ? '\t' : *p; p++; }
            else r += *p++;
        }
        p++;
        return r;
    }
    J value() {
        J v;
        ws();
        if (p >= e) return v;
        if (*p == '{') {
            v.t = J::OBJ; p++;
            for (ws(); p < e && *p != '}'; ws()) {
                std::string k = str(); ws(); p++;   // :
                v.o.push_back({k, value()});
                ws(); if (*p == ',') p++;
            }
            p++;
        } else if (*p == '[') {
            v.t = J::ARR; p++;
            for (ws(); p < e && *p != ']'; ws()) { v.a.push_back(value()); ws(); if (*p == ',') p++; }
            p++;
        } else if (*p == '"') { v.t = J::STR; v.s = str(); }
        else if (lit("true")) { v.t = J::BOOL; v.b = true; }
        else if (lit("false")) { v.t = J::BOOL; }
        else if (lit("null")) {}
        else { v.t = J::NUM; char* q; v.n = strtoll(p, &q, 10); p = q; }
        return v;
    }
};

// Python's json.dump(indent=1), so romset.json is the same file as romtool.py's
void dump(std::string& out, const J& v, int depth) {
    auto nl = [&](int d) { out += '\n'; out.append(size_t(d), ' '); };
    switch (v.t) {
    case J::NUL: out += "null"; break;
    case J::BOOL: out += v.b ? "true" : "false"; break;
    case J::NUM: out += std::to_string(v.n); break;
    case J::STR: out += '"'; out += v.s; out += '"'; break;
    case J::ARR:
        if (v.a.empty()) { out += "[]"; break; }
        out += '[';
        for (size_t i = 0; i < v.a.size(); i++) { if (i) out += ','; nl(depth + 1); dump(out, v.a[i], depth + 1); }
        nl(depth); out += ']';
        break;
    case J::OBJ:
        if (v.o.empty()) { out += "{}"; break; }
        out += '{';
        for (size_t i = 0; i < v.o.size(); i++) {
            if (i) out += ',';
            nl(depth + 1); out += '"'; out += v.o[i].first; out += "\": ";
            dump(out, v.o[i].second, depth + 1);
        }
        nl(depth); out += '}';
        break;
    }
}

J g_table;   // the game's table (use_table), read once at the start

const J& table() { return g_table["sets"]; }

const J* set_of(const std::string& name) {
    for (auto& kv : table().o) if (kv.first == name) return &kv.second;
    return nullptr;
}

uint32_t hex32(const std::string& s) { return uint32_t(strtoul(s.c_str(), nullptr, 16)); }

template <class F> void each_chip(const J& set, F f) {
    for (auto& r : set["regions"].a)
        for (auto& op : r["ops"].a)
            if (op["op"].s == "load") f(op);
}

bool is_dir(const std::string& p) { struct stat st; return !stat(p.c_str(), &st) && S_ISDIR(st.st_mode); }

bool ends_zip(const std::string& n) {
    if (n.size() < 4) return false;
    std::string x = n.substr(n.size() - 4);
    for (auto& c : x) c = char(tolower(c));
    return x == ".zip";
}

struct Zip {
    mz_zip_archive z{};
    bool ok = false;
    explicit Zip(const std::string& path) { ok = mz_zip_reader_init_file(&z, path.c_str(), 0); }
    ~Zip() { if (ok) mz_zip_reader_end(&z); }
};

// MAME's interleave_vroms: output 16-bit words alternate eight from part 1 and
// eight from part 2, each pair of words swapped; a part of 16 MB or less fills
// only the upper half (as MAME)
constexpr size_t VROM_BYTES = 0x4000000;
std::vector<uint8_t> interleave_vroms(const std::vector<uint8_t>& v1, const std::vector<uint8_t>& v2) {
    std::vector<uint8_t> out(VROM_BYTES, 0);
    const size_t start = v1.size() <= 0x1000000 ? VROM_BYTES / 2 : 0;
    const size_t n = (VROM_BYTES - start) / 2;   // bytes taken from each part
    for (size_t j = 0; j < n / 16; j++) {
        uint8_t* o = &out[start + j * 32];
        for (int h = 0; h < 2; h++) {
            const uint8_t* s = &(h ? v2 : v1)[j * 16];
            for (int i = 0; i < 16; i += 4) {   // 16-bit word w <-> w^1
                o[h * 16 + i + 0] = s[i + 2]; o[h * 16 + i + 1] = s[i + 3];
                o[h * 16 + i + 2] = s[i + 0]; o[h * 16 + i + 3] = s[i + 1];
            }
        }
    }
    return out;
}

bool write_file(const std::string& path, const uint8_t* d, size_t n) {
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return false;
    bool ok = fwrite(d, 1, n, f) == n;
    return fclose(f) == 0 && ok;
}

} // namespace

void use_table(const std::string& json) {
    Parser ps{json.data(), json.data() + json.size()};
    g_table = ps.value();
}

std::string board_value(const std::string& set, const std::string& key) {
    const J* s = set_of(set);
    return s ? (*s)[key].s : std::string();
}

std::vector<std::string> known_sets() {
    std::vector<std::string> r;
    for (auto& kv : table().o) r.push_back(kv.first);
    return r;
}

std::string description(const std::string& set) {
    const J* s = set_of(set);
    return s ? (*s)["description"].s : set;
}

Scan scan(const std::vector<std::string>& paths, const std::vector<std::string>& named) {
    Scan sc;
    std::set<uint32_t> wanted;
    std::set<std::string> names;   // the sets' zip names, lowercase, without .zip
    for (auto& kv : table().o) {
        each_chip(kv.second, [&](const J& op) { wanted.insert(hex32(op["crc"].s)); });
        names.insert(kv.first);
        if (!kv.second["parent"].s.empty()) names.insert(kv.second["parent"].s);
    }
    std::vector<std::string> files;
    std::set<std::string> seen;    // a folder given twice (roms/ also a common one) read once
    auto add_dir = [&](const std::string& p, bool by_name) {
        std::vector<std::string> in;
        if (DIR* d = opendir(p.c_str())) {
            while (dirent* e = readdir(d)) {
                if (!ends_zip(e->d_name)) continue;
                if (by_name) {
                    std::string n = e->d_name;
                    n.resize(n.size() - 4);
                    for (auto& c : n) c = char(tolower(c));
                    if (!names.count(n)) continue;
                }
                in.push_back(p + "/" + e->d_name);
            }
            closedir(d);
        }
        std::sort(in.begin(), in.end());
        for (auto& f : in) if (seen.insert(f).second) files.push_back(f);
    };
    for (auto& p : paths) {
        if (is_dir(p)) add_dir(p, false);
        else if (seen.insert(p).second) files.push_back(p);
    }
    for (auto& p : named) if (is_dir(p)) add_dir(p, true);
    for (auto& path : files) {
        Zip z(path);
        if (!z.ok) { sc.unreadable.push_back(path); continue; }
        const int zi = int(sc.zips.size());
        sc.zips.push_back(path);
        const mz_uint n = mz_zip_reader_get_num_files(&z.z);
        for (mz_uint i = 0; i < n; i++) {
            mz_zip_archive_file_stat st;
            if (!mz_zip_reader_file_stat(&z.z, i, &st) || st.m_is_directory) continue;
            if (wanted.count(st.m_crc32) && !sc.chips.count(st.m_crc32)) sc.chips[st.m_crc32] = {zi, i};
        }
    }
    return sc;
}

std::vector<SetStatus> status(const Scan& s) {
    std::vector<SetStatus> r;
    for (auto& kv : table().o) {
        SetStatus st;
        st.set = kv.first;
        st.description = kv.second["description"].s;
        st.parent = kv.second["parent"].s;
        std::set<uint32_t> others;
        for (auto& o : table().o)
            if (o.first != kv.first) each_chip(o.second, [&](const J& op) { others.insert(hex32(op["crc"].s)); });
        each_chip(kv.second, [&](const J& op) {
            st.total++;
            const uint32_t crc = hex32(op["crc"].s);
            if (s.chips.count(crc) && !others.count(crc)) st.own++;
            if (s.chips.count(crc)) st.have++;
            else st.missing.push_back(op["name"].s);
        });
        r.push_back(st);
    }
    return r;
}

std::vector<std::string> common_folders() {
    std::vector<std::string> r;
#ifndef __ANDROID__
    auto add = [&](const std::string& p) {
        if (is_dir(p) && std::find(r.begin(), r.end(), p) == r.end()) r.push_back(p);
    };
    // a frontend's roms folder: its arcade systems' folders, any case (EmuDeck
    // writes model3, others Model3, MAME)
    auto systems = [&](const std::string& roms) {
        std::vector<std::string> in;
        if (DIR* d = opendir(roms.c_str())) {
            while (dirent* e = readdir(d)) {
                std::string n = e->d_name;
                for (auto& c : n) c = char(tolower(c));
                if (n == "model3" || n == "supermodel" || n == "mame" || n == "arcade") in.push_back(roms + "/" + e->d_name);
            }
            closedir(d);
        }
        // Model 3's own folder first
        std::sort(in.begin(), in.end(), [](const std::string& a, const std::string& b) {
            auto rank = [](std::string s) {
                for (auto& c : s) c = char(tolower(c));
                return s.find("model3") != std::string::npos ? 0 : s.find("supermodel") != std::string::npos ? 1 : s.find("mame") != std::string::npos ? 2 : 3;
            };
            return rank(a) != rank(b) ? rank(a) < rank(b) : a < b;
        });
        for (auto& p : in) add(p);
    };
#ifdef _WIN32
    const char* up = getenv("USERPROFILE");
    const std::string home = up ? up : "";
    if (!home.empty()) { systems(home + "\\Emulation\\roms"); add(home + "\\mame\\roms"); }
    // every fixed and removable drive's (no "insert a disk" box for an empty one)
    const UINT old = SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);
    const DWORD drives = GetLogicalDrives();
    for (int i = 2; i < 26; i++) {   // C: on
        if (!(drives & (1u << i))) continue;
        const std::string root = std::string(1, char('A' + i)) + ":\\";
        const UINT t = GetDriveTypeA(root.c_str());
        if (t != DRIVE_FIXED && t != DRIVE_REMOVABLE) continue;
        systems(root + "Emulation\\roms");
        systems(root + "RetroBat\\roms");
        add(root + "MAME\\roms");
    }
    SetErrorMode(old);
#else
    auto subdirs = [](const std::string& p) {
        std::vector<std::string> in;
        if (DIR* d = opendir(p.c_str())) {
            while (dirent* e = readdir(d))
                if (e->d_name[0] != '.' && is_dir(p + "/" + e->d_name)) in.push_back(p + "/" + e->d_name);
            closedir(d);
        }
        std::sort(in.begin(), in.end());
        return in;
    };
    const char* h = getenv("HOME");
    const std::string home = h ? h : "";
    if (!home.empty()) {
        systems(home + "/Emulation/roms");      // EmuDeck (Steam Deck, Bazzite)
        systems(home + "/retrodeck/roms");      // RetroDECK
        add(home + "/.mame/roms");              // MAME
        add(home + "/mame/roms");
        add(home + "/.var/app/org.mamedev.MAME/.mame/roms");   // MAME's Flatpak
    }
    // EmuDeck or RetroDECK on an SD card or another drive: /run/media/<user>/<label>/
    // (the Steam Deck's own card: /run/media/mmcblk0p1/)
    for (const char* base : {"/run/media", "/media"})
        for (auto& a : subdirs(base)) {
            systems(a + "/Emulation/roms");
            systems(a + "/retrodeck/roms");
            for (auto& b : subdirs(a)) { systems(b + "/Emulation/roms"); systems(b + "/retrodeck/roms"); }
        }
#endif
#endif
    return r;
}

bool made(const std::string& root, const std::string& set) {
    struct stat st;
    return !stat((root + "/" + set + "/romset.json").c_str(), &st);
}

bool write_set(const Scan& sc, const std::string& name, const std::string& root,
               const std::function<void(float)>& progress, std::string& err) {
    const J* set = set_of(name);
    if (!set) { err = "unknown set " + name; return false; }
    auto prog = [&](float f) { if (progress) progress(f); };
    // the chips, read once each (CRC checked)
    int total = 0, done = 0;
    each_chip(*set, [&](const J&) { total++; });
    std::map<uint32_t, std::vector<uint8_t>> chip;
    std::vector<std::unique_ptr<Zip>> open(sc.zips.size());
    bool ok = true;
    each_chip(*set, [&](const J& op) {
        if (!ok) return;
        const uint32_t crc = hex32(op["crc"].s);
        auto at = sc.chips.find(crc);
        if (at == sc.chips.end()) { err = name + ": missing " + op["name"].s; ok = false; return; }
        if (chip.count(crc)) return;
        auto& z = open[size_t(at->second.zip)];
        if (!z) z = std::make_unique<Zip>(sc.zips[size_t(at->second.zip)]);
        size_t n = 0;
        void* d = z->ok ? mz_zip_reader_extract_to_heap(&z->z, at->second.index, &n, 0) : nullptr;
        if (!d) { err = sc.zips[size_t(at->second.zip)] + ": " + op["name"].s + ": damaged (could not be read)"; ok = false; return; }
        std::vector<uint8_t> b((uint8_t*)d, (uint8_t*)d + n);
        mz_free(d);
        if (uint32_t(mz_crc32(MZ_CRC32_INIT, b.data(), b.size())) != crc) { err = op["name"].s + ": damaged (CRC error)"; ok = false; return; }
        if ((long long)b.size() != op["size"].n) { err = op["name"].s + ": size " + std::to_string(b.size()) + ", expected " + std::to_string(op["size"].n); ok = false; return; }
        chip[crc] = std::move(b);
        prog(0.6f * float(++done) / float(total));
    });
    open.clear();
    if (!ok) return false;

    // the regions: MAME's ROMX_LOAD (groups of `group` bytes, reversed if asked,
    // placed from `offset` with `skip` bytes between) and ROM_COPY; unloaded parts zero
    std::vector<std::pair<std::string, std::vector<uint8_t>>> regions;
    auto region = [&](const std::string& tag) -> std::vector<uint8_t>* {
        for (auto& r : regions) if (r.first == tag) return &r.second;
        return nullptr;
    };
    for (auto& r : (*set)["regions"].a) {
        std::vector<uint8_t> buf(size_t(r["size"].n), 0);
        for (auto& op : r["ops"].a) {
            if (op["op"].s == "load") {
                const auto& d = chip[hex32(op["crc"].s)];
                const size_t g = size_t(op["group"].n), step = g + size_t(op["skip"].n), off = size_t(op["offset"].n);
                const bool rev = op["reverse"].b;
                const size_t n = d.size() / g;
                if (off + (n - 1) * step + g > buf.size()) { err = op["name"].s + ": does not fit its region"; return false; }
                for (size_t i = 0; i < n; i++)
                    for (size_t k = 0; k < g; k++) buf[off + i * step + k] = d[i * g + (rev ? g - 1 - k : k)];
            } else {   // ROM_COPY
                const std::vector<uint8_t>* src = &buf;
                if (op["from"].s != r["tag"].s) if (auto* o = region(op["from"].s)) src = o;
                const size_t from = size_t(op["src"].n), to = size_t(op["offset"].n), n = size_t(op["size"].n);
                memmove(&buf[to], &(*src)[from], n);
            }
        }
        regions.push_back({r["tag"].s, std::move(buf)});
    }
    chip.clear();
    prog(0.7f);

    // the files, into <set>.part/, then moved into <set>/ (romset.json last)
    const std::string dir = root + "/" + name, part = dir + ".part";
    plat::make_dir(root);
    plat::make_dir(part);
    J files; files.t = J::OBJ;
    std::vector<std::string> names;
    auto put = [&](const std::string& fname, const uint8_t* d, size_t n) {
        if (!ok) return;
        if (!write_file(part + "/" + fname, d, n)) { err = part + "/" + fname + ": could not be written"; ok = false; return; }
        J f; f.t = J::OBJ;
        J sz; sz.t = J::NUM; sz.n = (long long)n;
        char hx[16]; snprintf(hx, sizeof hx, "%08x", unsigned(mz_crc32(MZ_CRC32_INIT, d, n)));
        J c; c.t = J::STR; c.s = hx;
        f.o = {{"size", sz}, {"crc32", c}};
        files.o.push_back({fname, f});
        names.push_back(fname);
    };
    auto* user1 = region("user1");
    auto* user3 = region("user3");
    auto* user4 = region("user4");
    if (!user1 || !user3 || !user4 || user1->size() < 0x800000) { err = name + ": regions not understood"; return false; }
    put("crom.bin", user1->data(), 0x800000);
    put("crom_bank.bin", user1->data() + 0x800000, user1->size() - 0x800000);
    prog(0.8f);
    { auto v = interleave_vroms(*user3, *user4); put("vrom.bin", v.data(), v.size()); }
    prog(0.9f);
    static const std::pair<const char*, const char*> FILES[] = {
        {"audiocpu", "snd_prog.bin"}, {"samples", "snd_samples.bin"}, {"mpegcpu", "dsb_prog.bin"},
        {"mpeg", "dsb_mpeg.bin"}, {"drivebd", "drive_prog.bin"}};
    for (auto& r : regions) {
        size_t c = r.first.rfind(':');
        std::string leaf = c == std::string::npos ? r.first : r.first.substr(c + 1);
        for (auto& f : FILES) if (leaf == f.first) put(f.second, r.second.data(), r.second.size());
    }
    if (!ok) return false;
    // romset.json: the set's line of the table, the set, its files and chips
    J info; info.t = J::OBJ;
    for (auto& kv : set->o) if (kv.first != "regions") info.o.push_back(kv);
    J sn; sn.t = J::STR; sn.s = name;
    info.o.push_back({"set", sn});
    info.o.push_back({"files", files});
    J chips; chips.t = J::OBJ;
    each_chip(*set, [&](const J& op) { chips.o.push_back({op["name"].s, op["crc"]}); });
    info.o.push_back({"chips", chips});
    std::string js;
    dump(js, info, 0);
    if (!write_file(part + "/romset.json", (const uint8_t*)js.data(), js.size())) { err = part + "/romset.json: could not be written"; return false; }
    names.push_back("romset.json");
    plat::make_dir(dir);
    for (auto& n : names)
        if (!plat::replace_file(part + "/" + n, dir + "/" + n)) { err = dir + "/" + n + ": could not be moved"; return false; }
    rmdir(part.c_str());
    prog(1.0f);
    return true;
}

bool Job::start(const std::vector<std::string>& paths, const std::string& root, const std::vector<std::string>& named) {
    if (running) return false;
    if (th.joinable()) th.join();
    running = true;
    done = false;
    {
        std::lock_guard<std::mutex> l(mu);
        what = "Looking in the zips…";
        error.clear();
        wrote.clear();
    }
    th = std::thread([this, paths, root, named]() {
        plat::name_thread("rom import");
        Scan sc = scan(paths, named);
        std::vector<SetStatus> st = status(sc);
        { std::lock_guard<std::mutex> l(mu); scanned = st; }
        for (const SetStatus& s : st) {
            if (!s.complete() || made(root, s.set)) continue;
            std::string e;
            const std::string name = s.description;
            bool ok = write_set(sc, s.set, root, [&](float f) {
                char b[16];
                snprintf(b, sizeof b, " %d%%", int(f * 100));
                std::lock_guard<std::mutex> l(mu);
                what = "Making " + name + "…" + b;
            }, e);
            std::lock_guard<std::mutex> l(mu);
            if (ok) wrote.push_back(s.set);
            else { error = e; break; }
        }
        { std::lock_guard<std::mutex> l(mu); what.clear(); }
        done = true;
        running = false;
    });
    return true;
}

bool Job::finished(std::vector<std::string>& w, std::string& err) {
    if (!done.exchange(false)) return false;
    std::lock_guard<std::mutex> l(mu);
    w = wrote;
    err = error;
    return true;
}

} // namespace m3::roms
