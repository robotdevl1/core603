// The headless program's pictures, raw, into another program (--pipe):
// ffmpeg makes a clip of them and no PNG is written (a minute of 4K is some
// 80 GB of PNGs). A range of frames is one run of the command, opened at its
// first picture and closed after its last. TECHNICAL 5, "Pictures into a pipe".
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

namespace m3 {

struct PictureRange { uint64_t from = 0, until = 0; };   // both ends in

// "100-200,300-340" (or one frame, "100"); false: not that, or a range backwards or over another
inline bool parse_ranges(const std::string& s, std::vector<PictureRange>& out) {
    out.clear();
    for (const char* p = s.c_str();;) {
        char* e;
        if (*p < '0' || *p > '9') return false;
        PictureRange r;
        r.from = r.until = strtoull(p, &e, 10);
        if (*e == '-') {
            p = e + 1;
            if (*p < '0' || *p > '9') return false;
            r.until = strtoull(p, &e, 10);
        }
        if (r.until < r.from || (!out.empty() && r.from <= out.back().until)) return false;   // in order, apart
        out.push_back(r);
        if (!*e) return true;
        if (*e != ',') return false;
        p = e + 1;
    }
}

// {size} WxH, {rate} pictures a second as a fraction, {from} {until} the range's frames
inline std::string pipe_command(std::string c, const PictureRange& r, int w, int h, const std::string& rate) {
    const std::pair<const char*, std::string> words[] = {
        {"{size}", std::to_string(w) + "x" + std::to_string(h)}, {"{rate}", rate},
        {"{from}", std::to_string(r.from)}, {"{until}", std::to_string(r.until)}};
    for (auto& [k, v] : words)
        for (size_t at = 0; (at = c.find(k, at)) != std::string::npos; at += v.size()) c.replace(at, std::string(k).size(), v);
    return c;
}

class PicturePipe {
public:
    std::vector<PictureRange> ranges;
    std::string command, rate;
    bool failed = false;   // the command could not start, stopped reading, or ended with an error
    uint64_t pictures = 0;

    ~PicturePipe() { close(); }
    bool wants(uint64_t frame) const {
        for (auto& r : ranges) if (frame >= r.from && frame <= r.until) return true;
        return false;
    }
    // one picture, bytes R G B A, rows from the top
    void put(uint64_t frame, const uint32_t* rgba, int w, int h) {
        if (failed) return;
        for (auto& r : ranges) {
            if (frame < r.from || frame > r.until) continue;
            if (!f_) {
                const std::string c = pipe_command(command, r, w, h, rate);
#ifdef _WIN32
                f_ = _popen(c.c_str(), "wb");
#else
                f_ = popen(c.c_str(), "w");
#endif
                w_ = w; h_ = h;
                if (!f_) { fprintf(stderr, "pipe: cannot run %s\n", c.c_str()); failed = true; return; }
            }
            const size_t n = size_t(w) * size_t(h);
            if (w != w_ || h != h_ || fwrite(rgba, 4, n, f_) != n) {
                fprintf(stderr, "pipe: frame %llu not written\n", (unsigned long long)frame);
                failed = true;
                close();
                return;
            }
            pictures++;
            if (frame == r.until) close();
            return;
        }
    }
    void close() {
        if (!f_) return;
#ifdef _WIN32
        const int rc = _pclose(f_);
#else
        const int rc = pclose(f_);
#endif
        f_ = nullptr;
        if (rc != 0) { fprintf(stderr, "pipe: the command ended with an error (%d)\n", rc); failed = true; }
    }

private:
    FILE* f_ = nullptr;
    int w_ = 0, h_ = 0;
};
}
