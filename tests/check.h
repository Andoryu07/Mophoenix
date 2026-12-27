// Just enough of a test framework.
#pragma once
#include <exception>
#include <cstdlib>
#include <iostream>
#include <utility>

#include "util.h"

inline int failures = 0;
#define CHECK(x) ((x) ? void() : (void)(failures++, std::cerr << "line " << __LINE__ << ": failed: " #x "\n"))
#define CHECK_EQ(a, b) checkEq((a), (b), #a " == " #b, __LINE__)
template <class T, class U> void checkEq(const T& a, const U& b, const char* what, int line) {
    if (a == T(b)) return;
    failures++;
    std::cerr << "line " << line << ": failed: " << what << " (got " << a << ")\n";
}
template <class F> bool fails(F f) {
    try {
        f();
    } catch (const mpx::Error&) {
        return true;
    }
    return false;
}

// MPX_ONLY can name the tests to run, like "pen,report", to run parts side by side.
template <size_t N> int runTests(const std::pair<const char*, void (*)()> (&tests)[N]) {
    const char* only = std::getenv("MPX_ONLY");
    for (auto& t : tests) {
        if (only && ("," + std::string(only) + ",").find("," + std::string(t.first) + ",") == std::string::npos) continue;
        int before = failures;
        try {
            t.second();
        } catch (const std::exception& e) {
            failures++;
            std::cerr << "unexpected error: " << e.what() << "\n";
        }
        std::cout << (failures == before ? "ok      " : "FAILED  ") << t.first << std::endl;
    }
    return failures != 0;
}
