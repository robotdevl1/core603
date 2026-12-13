#include "rom_file.h"
#include <cstdio>
#include <cstdlib>
#include <utility>
#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace plat {

RomFile& RomFile::operator=(RomFile&& o) noexcept {
    if (this == &o) return *this;
    reset();
    data_ = std::exchange(o.data_, nullptr);
    size_ = std::exchange(o.size_, 0);
    mapped_ = std::exchange(o.mapped_, false);
    copy_ = std::move(o.copy_);
    o.copy_.clear();
#ifdef _WIN32
    mapping_ = std::exchange(o.mapping_, nullptr);
#endif
    return *this;
}

void RomFile::reset() {
    if (mapped_ && data_) {
#ifdef _WIN32
        UnmapViewOfFile(data_);
        if (mapping_) CloseHandle(mapping_);
        mapping_ = nullptr;
#else
        munmap(const_cast<uint8_t*>(data_), size_);
#endif
    }
    data_ = nullptr;
    size_ = 0;
    mapped_ = false;
    copy_.clear();
    copy_.shrink_to_fit();
}

bool RomFile::open(const std::string& path, size_t expect) {
    reset();
    static const bool no_map = getenv("M3_NO_MMAP") != nullptr;   // tests: read into memory as before
    if (!no_map) {
#ifdef _WIN32
        HANDLE f = CreateFileA(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f == INVALID_HANDLE_VALUE) return false;
        LARGE_INTEGER n{};
        if (!GetFileSizeEx(f, &n) || (expect && size_t(n.QuadPart) != expect)) { CloseHandle(f); return false; }
        if (n.QuadPart > 0) {
            HANDLE m = CreateFileMappingA(f, nullptr, PAGE_READONLY, 0, 0, nullptr);
            void* p = m ? MapViewOfFile(m, FILE_MAP_READ, 0, 0, 0) : nullptr;
            CloseHandle(f);   // the mapping keeps the file
            if (p) {
                data_ = static_cast<const uint8_t*>(p);
                size_ = size_t(n.QuadPart);
                mapped_ = true;
                mapping_ = m;
                return true;
            }
            if (m) CloseHandle(m);
        } else CloseHandle(f);
#else
        const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
        if (fd < 0) return false;
        struct stat st{};
        if (fstat(fd, &st) != 0 || (expect && size_t(st.st_size) != expect)) { ::close(fd); return false; }
        if (st.st_size > 0) {
            void* p = mmap(nullptr, size_t(st.st_size), PROT_READ, MAP_PRIVATE, fd, 0);
            ::close(fd);   // the mapping keeps the file
            if (p != MAP_FAILED) {
                madvise(p, size_t(st.st_size), MADV_RANDOM);   // no read-ahead: a bank is read where the game reads
                data_ = static_cast<const uint8_t*>(p);
                size_ = size_t(st.st_size);
                mapped_ = true;
                return true;
            }
        } else ::close(fd);
#endif
    }
    // the fallback: the file read whole
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    const long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n < 0 || (expect && size_t(n) != expect)) { fclose(f); return false; }
    copy_.resize(size_t(n));
    const bool ok = fread(copy_.data(), 1, copy_.size(), f) == copy_.size();
    fclose(f);
    if (!ok) { copy_.clear(); return false; }
    data_ = copy_.data();
    size_ = copy_.size();
    return true;
}

} // namespace plat
