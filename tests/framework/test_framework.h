/**
 * @file test_framework.h
 * @brief A deliberately tiny, dependency-free unit test harness.
 *
 * We considered Unity/CMocka/Check, but a 40-line header keeps the project
 * free of third-party test dependencies while still giving file:line
 * diagnostics, per-test PASS/FAIL lines and a non-zero exit code on failure
 * (which is all CTest needs).
 */
#ifndef SA_TESTS_TEST_FRAMEWORK_H
#define SA_TESTS_TEST_FRAMEWORK_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int sa_test_failures = 0;
static int sa_test_count = 0;

#define CHECK(cond)                                                                    \
    do {                                                                               \
        if (!(cond)) {                                                                 \
            fprintf(stderr, "  %s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            ++sa_test_failures;                                                        \
        }                                                                              \
    } while (0)

#define CHECK_EQ_INT(actual, expected)                                                  \
    do {                                                                                \
        const long long sa_a_ = (long long)(actual);                                    \
        const long long sa_e_ = (long long)(expected);                                  \
        if (sa_a_ != sa_e_) {                                                           \
            fprintf(stderr, "  %s:%d: CHECK_EQ failed: %s == %lld, expected %s == %lld\n", \
                    __FILE__, __LINE__, #actual, sa_a_, #expected, sa_e_);              \
            ++sa_test_failures;                                                         \
        }                                                                               \
    } while (0)

#define CHECK_STR_EQ(actual, expected)                                                         \
    do {                                                                                       \
        if (strcmp((actual), (expected)) != 0) {                                               \
            fprintf(stderr, "  %s:%d: CHECK_STR_EQ failed: \"%s\" != \"%s\"\n", __FILE__,      \
                    __LINE__, (actual), (expected));                                           \
            ++sa_test_failures;                                                                \
        }                                                                                      \
    } while (0)

/* Portable millisecond sleep (usleep is not part of POSIX.1-2008). */
static inline void sa_test_sleep_ms(long ms)
{
    const struct timespec pause = {ms / 1000, (ms % 1000) * 1000000L};
    nanosleep(&pause, NULL);
}

#define RUN_TEST(fn)                                                       \
    do {                                                                   \
        const int sa_before_ = sa_test_failures;                           \
        ++sa_test_count;                                                   \
        fn();                                                              \
        printf("[%s] %s\n", sa_test_failures == sa_before_ ? "PASS" : "FAIL", #fn); \
        fflush(stdout); /* keep progress visible even if a later test hangs */      \
    } while (0)

#define TEST_SUMMARY()                                                                \
    (printf("%d test(s), %d failed check(s)\n", sa_test_count, sa_test_failures),    \
     sa_test_failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE)

#endif /* SA_TESTS_TEST_FRAMEWORK_H */
