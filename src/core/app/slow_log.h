#pragma once
// The slow-play report (bug 18: SB's frame rate fell to single digits partway
// through a race, not seen again on purpose): each 5 s of play, the game
// thread and the picture thread check their own pace; a slow stretch is one
// line on the console and in <save>/slow.log (at most 200 lines a run).
// The app shell's (core); moved from main.cpp (core split step 6a). Our code (MIT).
#include <cstdio>
#include <ctime>
#include <mutex>
#include <string>

namespace app {

class SlowLog {
public:
    explicit SlowLog(std::string path) : path(std::move(path)) {}
    void note(const std::string& line) {
        std::lock_guard<std::mutex> l(mu);
        if (lines++ >= 200) return;
        printf("%s\n", line.c_str());
        if (FILE* f = fopen(path.c_str(), "a")) { fprintf(f, "%s\n", line.c_str()); fclose(f); }
    }
    // the local time, for a line's start
    static std::string stamp() {
        char t[32]; const time_t now = time(nullptr); strftime(t, sizeof t, "%Y-%m-%d %H:%M:%S", localtime(&now));
        return std::string(t);
    }
private:
    std::string path;
    std::mutex mu;
    int lines = 0;
};

} // namespace app
