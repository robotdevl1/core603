#pragma once
// A file read only, mapped into memory (Linux, Android: mmap; Windows: a file
// mapping): the ROMs the boards and packs only read (TECHNICAL 2 "The ROMs
// mapped from their files"). Its pages are the system's page cache: only those
// read are in memory, the system drops them under pressure instead of swapping
// them, and two mappings of one file share them. The pages are read-only: a
// write to them faults. Where mapping fails (or M3_NO_MMAP=1) the file is read
// into a buffer of its own, with the same interface.
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace plat {
class RomFile {
public:
    RomFile() = default;
    ~RomFile() { reset(); }
    RomFile(const RomFile&) = delete;
    RomFile& operator=(const RomFile&) = delete;
    RomFile(RomFile&& o) noexcept { *this = std::move(o); }
    RomFile& operator=(RomFile&& o) noexcept;

    // the whole file; expect: its size (0: any); false if missing, unreadable or another size
    bool open(const std::string& path, size_t expect = 0);
    void reset();
    const uint8_t* data() const { return data_; }
    size_t size() const { return size_; }
    bool empty() const { return size_ == 0; }
    uint8_t operator[](size_t i) const { return data_[i]; }
    bool mapped() const { return mapped_; }

private:
    const uint8_t* data_ = nullptr;
    size_t size_ = 0;
    bool mapped_ = false;
    std::vector<uint8_t> copy_;   // the fallback
#ifdef _WIN32
    void* mapping_ = nullptr;     // the file mapping's handle
#endif
};
} // namespace plat
