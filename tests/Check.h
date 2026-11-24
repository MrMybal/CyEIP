#pragma once

// Minimal test harness with no dependency: CYEIP_TEST registers a case,
// CYEIP_CHECK records a failure and keeps going. Run with an optional name filter.

#include <cstdio>
#include <vector>

namespace cyeip::test {

struct Case {
    const char *name;
    void (*run)();
};

inline std::vector<Case> &cases() {
    static std::vector<Case> all;
    return all;
}

inline int &failures() {
    static int count = 0;
    return count;
}

struct Registrar {
    Registrar(const char *name, void (*run)()) {
        cases().push_back({name, run});
    }
};

inline void fail(const char *file, int line, const char *expression) {
    ++failures();
    std::fprintf(stderr, "%s:%d: check failed: %s\n", file, line, expression);
}

} // namespace cyeip::test

#define CYEIP_TEST(name)                                                                                        \
    static void name();                                                                                         \
    static const ::cyeip::test::Registrar name##_registrar{#name, &name};                                       \
    static void name()

#define CYEIP_CHECK(expression)                                                                                 \
    do {                                                                                                        \
        if (!(expression))                                                                                      \
            ::cyeip::test::fail(__FILE__, __LINE__, #expression);                                               \
    } while (false)
