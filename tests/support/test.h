/*
 * A test framework small enough to run on bare metal.
 *
 * Every test program builds twice: natively (run directly) and for Blackfin
 * (run in bfin-elf-run). Same source, same expectations, so a passing pair
 * proves host and device compute identical bits.
 *
 *   static void test_something(void) { CHECK(1 + 1 == 2); CHECK_EQ_I(x, 3); }
 *   int main(void) { RUN(test_something); return test_summary(); }
 */
#ifndef JIM_TEST_H
#define JIM_TEST_H

#include <stdint.h>

void test_print(const char *text);
void test_print_int(int64_t value);
void test_print_hex(uint32_t value);

extern int test_failures;

void test_fail_at(const char *file, int line, const char *expression);
void test_fail_int(const char *file, int line, const char *expression, int64_t got, int64_t want);
int test_summary(void);

#define CHECK(cond) \
    do { \
        if (!(cond)) test_fail_at(__FILE__, __LINE__, #cond); \
    } while (0)

#define CHECK_EQ_I(got, want) \
    do { \
        int64_t got_ = (int64_t)(got), want_ = (int64_t)(want); \
        if (got_ != want_) test_fail_int(__FILE__, __LINE__, #got " == " #want, got_, want_); \
    } while (0)

#define RUN(fn) \
    do { \
        test_print("  " #fn "\n"); \
        fn(); \
    } while (0)

#endif
