#pragma once
// Zips chosen in Android's file picker come as content:// addresses, which
// only SDL can read: copied on a thread of their own into roms/picked-NAME.zip
// before the import (docs/ANDROID.md phase 4; TECHNICAL 17). The copies are
// removed once no game waits for another zip (ZipCopy::remove_copies).
// The app shell's (core); moved from main.cpp (core split step 6a). Our code (MIT).
#include "core/platform/fs.h"
#include <SDL3/SDL.h>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace app {

class ZipCopy {
public:
    ~ZipCopy() { if (th.joinable()) th.join(); }
    static bool needs(const std::string& path) { return path.rfind("content://", 0) == 0; }
    bool busy() const { return running; }
    // false if one is running
    bool start(std::vector<std::string> uris, const std::string& dir) {
        if (running) return false;
        if (th.joinable()) th.join();
        running = true; done = false; mb = 0;
        th = std::thread([this, uris, dir] {
            std::vector<std::string> out;
            std::string e;
            for (size_t i = 0; i < uris.size(); i++) {
                std::string path = dir + "/picked-" + name_of(uris[i], int(i)), part = path + ".part";
                if (!copy_one(uris[i], part)) { e = "could not read " + name_of(uris[i], int(i)) + " (" + SDL_GetError() + ")"; remove(part.c_str()); continue; }
                if (!plat::replace_file(part, path)) { e = "could not write " + path; remove(part.c_str()); continue; }
                printf("zips: copied %s to %s\n", uris[i].c_str(), path.c_str());
                out.push_back(path);
            }
            std::lock_guard<std::mutex> l(mu);
            copied = out; error = e;
            done = true; running = false;
        });
        return true;
    }
    // a finished copy's news (once): the files made, what went wrong
    bool finished(std::vector<std::string>& files, std::string& err) {
        if (!done.exchange(false)) return false;
        std::lock_guard<std::mutex> l(mu);
        files = copied; err = error;
        return true;
    }
    int megabytes() const { return mb; }
    // the copies in dir (picked-*.zip, this run's and earlier runs') removed; none while copying
    void remove_copies(const std::string& dir) {
        if (running) return;
        std::vector<std::string> gone;
        if (DIR* d = opendir(dir.c_str())) {
            while (dirent* e = readdir(d)) if (strncmp(e->d_name, "picked-", 7) == 0) gone.push_back(dir + "/" + e->d_name);
            closedir(d);
        }
        for (auto& p : gone) if (remove(p.c_str()) == 0) printf("zips: removed the copy %s\n", p.c_str());
    }
private:
    // the zip's own name from the address's last part (Android's documents:
    // "primary%3ADownload%2Fdayto2pe.zip"), else a number
    static std::string name_of(const std::string& uri, int n) {
        std::string s;
        for (size_t i = uri.rfind('/') + 1; i < uri.size(); i++) {
            if (uri[i] == '%' && i + 2 < uri.size()) { s += char(strtol(uri.substr(i + 1, 2).c_str(), nullptr, 16)); i += 2; }
            else s += uri[i];
        }
        size_t cut = s.find_last_of("/:");
        if (cut != std::string::npos) s = s.substr(cut + 1);
        std::string low = s;
        for (char& c : low) c = char(std::tolower((unsigned char)c));
        bool ok = low.size() > 4 && low.compare(low.size() - 4, 4, ".zip") == 0;
        for (char c : s) ok &= c != '\\' && c >= ' ';
        return ok ? s : std::to_string(n + 1) + ".zip";
    }
    bool copy_one(const std::string& uri, const std::string& to) {
        SDL_IOStream* in = SDL_IOFromFile(uri.c_str(), "rb");
        if (!in) return false;
        FILE* f = fopen(to.c_str(), "wb");
        bool ok = f != nullptr;
        std::vector<char> buf(1 << 20);
        long long total = 0;
        while (ok) {
            size_t n = SDL_ReadIO(in, buf.data(), buf.size());
            if (n == 0) { ok = SDL_GetIOStatus(in) == SDL_IO_STATUS_EOF; break; }
            ok = fwrite(buf.data(), 1, n, f) == n;
            total += (long long)n;
            mb = int(total >> 20);
        }
        if (f && fclose(f) != 0) ok = false;
        SDL_CloseIO(in);
        return ok && total > 0;
    }
    std::thread th;
    std::atomic<bool> running{false}, done{false};
    std::atomic<int> mb{0};
    std::mutex mu;
    std::vector<std::string> copied;
    std::string error;
};

} // namespace app
