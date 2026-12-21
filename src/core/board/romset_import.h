// The player's ROM zips -> data/<set>/, the memories as the Model 3 board
// sees them (the same files, byte for byte, as tools/romtool.py; TECHNICAL 1b
// and 16). Chips are found by CRC-32 in any zip (any file or zip name; split
// or merged sets) and laid out by the tables the game gives (use_table: MAME
// 0.289's, read by the game's tools; Cab603's tools/romsets.json). Ours, MIT.
#pragma once
#include <cstdint>
#include <functional>
#include <atomic>
#include <map>
#include <mutex>
#include <thread>
#include <string>
#include <vector>

namespace m3::roms {

// where each wanted chip was found
struct Scan {
    std::vector<std::string> zips;                       // the zip files looked in
    struct At { int zip; uint32_t index; };
    std::map<uint32_t, At> chips;                        // CRC-32 -> zip and entry
    std::vector<std::string> unreadable;                 // paths that were not zips
};

struct SetStatus {
    std::string set, description, parent;                // parent: MAME's (scudplus: scud)
    int have = 0, total = 0;
    int own = 0;                                         // found chips no other known set has (0: nothing of this game given)
    std::vector<std::string> missing;                    // chip names
    bool complete() const { return total && have == total; }
};

// the game's table of sets (its romsets.json text; GameModule::romsets()):
// given once at the start, before anything below; none given, no sets known
void use_table(const std::string& json);
// a set's board field in the table as text ("scsi": "c1000000"), "" when absent or null
std::string board_value(const std::string& set, const std::string& key);

// the sets the program knows, in the table's order (Cab603's: dayto2pe, daytona2, scudplus)
std::vector<std::string> known_sets();
std::string description(const std::string& set);

// zips and folders (their *.zip, not below) looked through for the known sets' chips;
// then the folders in `named`, where only zips named as a known set or its parent
// (dayto2pe.zip, scud.zip...) are opened: a whole MAME collection stays quick
Scan scan(const std::vector<std::string>& paths, const std::vector<std::string>& named = {});

// where other programs keep arcade zips, those found on this machine (looked
// in after roms/, by name only; TECHNICAL 16 "The common ROM folders"):
// EmuDeck's and RetroDECK's roms/model3, mame, arcade (in the home folder and on
// mounted drives), MAME's roms (Linux: ~/.mame/roms, its Flatpak's; Windows:
// X:\MAME\roms), RetroBat's. Empty on Android (the app sees only its own folder).
std::vector<std::string> common_folders();
std::vector<SetStatus> status(const Scan& s);

// writes root/<set>/ (through root/<set>.part/; files already there that are
// not ours, such as logo.png, are kept); progress 0..1
bool write_set(const Scan& s, const std::string& set, const std::string& root,
               const std::function<void(float)>& progress, std::string& err);

// root/<set>/romset.json is there (romset.json is written last)
bool made(const std::string& root, const std::string& set);

// the import on a thread of its own (the window's ROMs screen): every set
// complete in the paths and not yet made is written into root
class Job {
public:
    ~Job() { if (th.joinable()) th.join(); }
    // false if one is running
    bool start(const std::vector<std::string>& paths, const std::string& root, const std::vector<std::string>& named = {});
    bool busy() const { return running; }
    // a finished job's news (once): the sets written; err what went wrong
    bool finished(std::vector<std::string>& written, std::string& err);
    // what it is doing ("Making Scud Race Plus… 40%"), and the last scan
    std::string doing() const { std::lock_guard<std::mutex> l(mu); return what; }
    std::vector<SetStatus> last_scan() const { std::lock_guard<std::mutex> l(mu); return scanned; }
private:
    std::thread th;
    std::atomic<bool> running{false}, done{false};
    mutable std::mutex mu;
    std::string what, error;
    std::vector<std::string> wrote;
    std::vector<SetStatus> scanned;
};

} // namespace m3::roms
