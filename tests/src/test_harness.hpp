#ifndef GFX3_TEST_HARNESS_HPP
#define GFX3_TEST_HARNESS_HPP
// Minimal self-registering test runner. No heap: tests link into a static list.
//
//   TEST(pixel_basics) {
//       CHECK(1 + 1 == 2);
//       CHECK_EQ(a, b);          // integral values, both printed on failure
//   }
//
// Run all:            gfx3_test
// Run by substring:   gfx3_test pixel
#include <stdio.h>
#include <string.h>

namespace test {
struct test_case {
    const char* name;
    void (*fn)();
    test_case* next;
};
struct registry {
    static test_case*& head() { static test_case* h = nullptr; return h; }
    static test_case*& tail() { static test_case* t = nullptr; return t; }
    static int& failures() { static int f = 0; return f; }
    static int& checks() { static int c = 0; return c; }
    // keep registration order (static init order within one TU is declaration order)
    static void add(test_case* tc) {
        if (!head()) { head() = tc; } else { tail()->next = tc; }
        tail() = tc;
    }
};
struct registrar {
    registrar(test_case* tc) { registry::add(tc); }
};
inline void fail(const char* file, int line, const char* expr) {
    ++registry::failures();
    printf("    FAIL %s:%d: %s\n", file, line, expr);
}
inline int run_all(const char* filter) {
    int ran = 0, failed_tests = 0;
    for (test_case* tc = registry::head(); tc; tc = tc->next) {
        if (filter && !strstr(tc->name, filter)) continue;
        const int before = registry::failures();
        printf("[ RUN  ] %s\n", tc->name);
        tc->fn();
        const bool ok = registry::failures() == before;
        printf("[ %s ] %s\n", ok ? " OK " : "FAIL", tc->name);
        ++ran;
        if (!ok) ++failed_tests;
    }
    printf("\n%d test(s), %d check(s), %d failed test(s)\n", ran, registry::checks(), failed_tests);
    return failed_tests ? 1 : 0;
}
}  // namespace test

#define TEST(name)                                                        \
    static void test_fn_##name();                                         \
    static ::test::test_case test_tc_##name{#name, &test_fn_##name, nullptr}; \
    static ::test::registrar test_reg_##name(&test_tc_##name);            \
    static void test_fn_##name()

#define CHECK(...)                                                        \
    do {                                                                  \
        ++::test::registry::checks();                                     \
        if (!(__VA_ARGS__)) ::test::fail(__FILE__, __LINE__, #__VA_ARGS__); \
    } while (0)

#define CHECK_EQ(a, b)                                                    \
    do {                                                                  \
        ++::test::registry::checks();                                     \
        const auto va_ = (a);                                             \
        const auto vb_ = (b);                                             \
        if (!(va_ == vb_)) {                                              \
            ::test::fail(__FILE__, __LINE__, #a " == " #b);               \
            printf("         lhs=0x%llX rhs=0x%llX\n",                    \
                   (unsigned long long)va_, (unsigned long long)vb_);     \
        }                                                                 \
    } while (0)

// compile-time check that also counts toward the report
#define STATIC_CHECK(...)                                                 \
    do {                                                                  \
        static_assert(__VA_ARGS__, #__VA_ARGS__);                         \
        ++::test::registry::checks();                                     \
    } while (0)

#endif
