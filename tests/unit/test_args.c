#include "common/args.h"
#include "common/status.h"
#include "test_framework.h"

static void test_parses_valid_numbers(void)
{
    unsigned long value = 0;
    CHECK_EQ_INT(sa_parse_ulong("42", 0, 100, &value), SA_OK);
    CHECK_EQ_INT(value, 42);
    CHECK_EQ_INT(sa_parse_ulong("0", 0, 100, &value), SA_OK);
    CHECK_EQ_INT(value, 0);
    CHECK_EQ_INT(sa_parse_ulong("100", 0, 100, &value), SA_OK);
    CHECK_EQ_INT(value, 100);
}

static void test_rejects_garbage_and_leaves_output_untouched(void)
{
    unsigned long value = 7;
    CHECK_EQ_INT(sa_parse_ulong("", 0, 100, &value), SA_ERR_INVALID_ARG);
    CHECK_EQ_INT(sa_parse_ulong("abc", 0, 100, &value), SA_ERR_INVALID_ARG);
    CHECK_EQ_INT(sa_parse_ulong("12abc", 0, 100, &value), SA_ERR_INVALID_ARG);
    CHECK_EQ_INT(sa_parse_ulong("-1", 0, 100, &value), SA_ERR_INVALID_ARG);
    CHECK_EQ_INT(sa_parse_ulong(" 5", 0, 100, &value), SA_ERR_INVALID_ARG);
    CHECK_EQ_INT(sa_parse_ulong("+5", 0, 100, &value), SA_ERR_INVALID_ARG);
    CHECK_EQ_INT(sa_parse_ulong(NULL, 0, 100, &value), SA_ERR_INVALID_ARG);
    CHECK_EQ_INT(value, 7);
}

static void test_rejects_out_of_range(void)
{
    unsigned long value = 0;
    CHECK_EQ_INT(sa_parse_ulong("101", 0, 100, &value), SA_ERR_INVALID_ARG);
    CHECK_EQ_INT(sa_parse_ulong("4", 5, 100, &value), SA_ERR_INVALID_ARG);
    CHECK_EQ_INT(sa_parse_ulong("99999999999999999999999", 0, 100, &value), SA_ERR_INVALID_ARG);
}

static void test_parse_port(void)
{
    uint16_t port = 0;
    CHECK_EQ_INT(sa_parse_port("5555", &port), SA_OK);
    CHECK_EQ_INT(port, 5555);
    CHECK_EQ_INT(sa_parse_port("65535", &port), SA_OK);
    CHECK_EQ_INT(sa_parse_port("0", &port), SA_ERR_INVALID_ARG);
    CHECK_EQ_INT(sa_parse_port("65536", &port), SA_ERR_INVALID_ARG);
    CHECK_EQ_INT(sa_parse_port("80", NULL), SA_ERR_INVALID_ARG);
}

static void test_status_strings_are_never_null(void)
{
    for (int s = SA_OK; s <= SA_ERR_RESOURCE; ++s) {
        CHECK(sa_status_str((sa_status)s) != NULL);
    }
    CHECK_STR_EQ(sa_status_str(SA_OK), "ok");
}

int main(void)
{
    RUN_TEST(test_parses_valid_numbers);
    RUN_TEST(test_rejects_garbage_and_leaves_output_untouched);
    RUN_TEST(test_rejects_out_of_range);
    RUN_TEST(test_parse_port);
    RUN_TEST(test_status_strings_are_never_null);
    return TEST_SUMMARY();
}
