// The test programs' shared part (our code, MIT): checks, a temporary folder, the
// runner. core603_tests.cpp (the core) and cab603_tests.cpp (Cab603's own) use it;
// TECHNICAL 18 "The tests".
#pragma once
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <random>
#include <string>
#include <vector>

namespace fs = std::filesystem;

inline int failures = 0;
#define CHECK(c) do { if (!(c)) { failures++; fprintf(stderr, "  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)
#define CHECK_EQ(a, b) do { auto a_ = (a); auto b_ = (b); if (!(a_ == b_)) { failures++; \
    fprintf(stderr, "  FAIL %s:%d: %s == %s (0x%llx against 0x%llx)\n", __FILE__, __LINE__, #a, #b, \
            (unsigned long long)a_, (unsigned long long)b_); } } while (0)

// one folder per run, removed by run_tests at the end
inline fs::path temp_dir() {
    static fs::path d = [] {
        fs::path p = fs::temp_directory_path() / ("core603_tests_" + std::to_string(std::random_device{}()));
        fs::create_directories(p);
        return p;
    }();
    return d;
}

struct Test { const char* name; std::function<void()> fn; };

// every test, or the one named by the first argument
inline int run_tests(int argc, char** argv, const std::vector<Test>& tests) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    const std::string only = argc > 1 ? argv[1] : "";
    int ran = 0;
    for (auto& t : tests) {
        if (!only.empty() && only != t.name) continue;
        const int before = failures;
        printf("%s\n", t.name);
        t.fn();
        printf("  %s\n", failures == before ? "ok" : "FAILED");
        ran++;
    }
    std::error_code ec;
    fs::remove_all(temp_dir(), ec);
    if (!ran) { fprintf(stderr, "no test named %s\n", only.c_str()); return 2; }
    printf(failures ? "%d failure(s)\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
