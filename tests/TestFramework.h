#pragma once
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

struct TestCase { const char* suite; const char* name; void (*fn)(); };
std::vector<TestCase>& registry();
extern int gFailures;
struct Registrar { Registrar(const char* s, const char* n, void (*f)()) { registry().push_back({s, n, f}); } };

#define TEST(suite, name) \
    static void suite##_##name(); \
    static Registrar suite##_##name##_reg(#suite, #name, suite##_##name); \
    static void suite##_##name()
#define CHECK(c) do { if (!(c)) { ++gFailures; std::printf("  CHECK failed %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)
#define CHECK_NEAR(a, b, tol) do { const double a_ = (a), b_ = (b); if (!(std::abs(a_ - b_) <= (tol))) { \
    ++gFailures; std::printf("  CHECK failed %s:%d  %s=%g vs %g (tol %g)\n", __FILE__, __LINE__, #a, a_, b_, double(tol)); } } while (0)

inline std::string tempDir(const std::string& name) {
    const auto p = std::filesystem::temp_directory_path() / ("sfim_test_" + name);
    std::filesystem::remove_all(p);
    std::filesystem::create_directories(p);
    const auto u = p.u8string();
    return {u.begin(), u.end()};
}
