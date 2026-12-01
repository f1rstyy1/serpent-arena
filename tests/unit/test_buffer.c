#include "common/buffer.h"
#include "test_framework.h"

static void test_roundtrip_integers_big_endian(void)
{
    uint8_t storage[7];
    sa_writer writer;
    sa_writer_init(&writer, storage, sizeof storage);
    sa_write_u8(&writer, 0xAB);
    sa_write_u16(&writer, 0x1234);
    sa_write_u32(&writer, 0xDEADBEEF);
    CHECK(!writer.overflow);
    CHECK_EQ_INT(writer.length, 7);
    /* network byte order on the wire */
    CHECK_EQ_INT(storage[1], 0x12);
    CHECK_EQ_INT(storage[2], 0x34);
    CHECK_EQ_INT(storage[3], 0xDE);

    sa_reader reader;
    sa_reader_init(&reader, storage, writer.length);
    CHECK_EQ_INT(sa_read_u8(&reader), 0xAB);
    CHECK_EQ_INT(sa_read_u16(&reader), 0x1234);
    CHECK_EQ_INT(sa_read_u32(&reader), 0xDEADBEEF);
    CHECK(!reader.underflow);
    CHECK_EQ_INT(sa_reader_remaining(&reader), 0);
}

static void test_writer_overflow_is_sticky(void)
{
    uint8_t storage[3];
    sa_writer writer;
    sa_writer_init(&writer, storage, sizeof storage);
    sa_write_u16(&writer, 1);
    sa_write_u16(&writer, 2); /* does not fit */
    CHECK(writer.overflow);
    sa_write_u8(&writer, 3); /* would fit, but overflow is sticky */
    CHECK(writer.overflow);
    CHECK_EQ_INT(writer.length, 2);
}

static void test_reader_underflow_returns_zero_and_is_sticky(void)
{
    const uint8_t data[] = {0x01, 0x02, 0x03};
    sa_reader reader;
    sa_reader_init(&reader, data, sizeof data);
    CHECK_EQ_INT(sa_read_u32(&reader), 0);
    CHECK(reader.underflow);
    CHECK_EQ_INT(sa_read_u8(&reader), 0); /* sticky even though 1 byte would fit */
    CHECK_EQ_INT(sa_reader_remaining(&reader), 0);
}

static void test_read_bytes_zero_fills_on_underflow(void)
{
    const uint8_t data[] = {'h', 'i'};
    char out[4] = {'x', 'x', 'x', 'x'};
    sa_reader reader;
    sa_reader_init(&reader, data, sizeof data);
    sa_read_bytes(&reader, out, sizeof out);
    CHECK(reader.underflow);
    CHECK_EQ_INT(out[0], 0);
    CHECK_EQ_INT(out[3], 0);
}

static void test_null_storage_behaves_as_empty(void)
{
    sa_writer writer;
    sa_writer_init(&writer, NULL, 100);
    sa_write_u8(&writer, 1);
    CHECK(writer.overflow);

    sa_reader reader;
    sa_reader_init(&reader, NULL, 100);
    (void)sa_read_u8(&reader);
    CHECK(reader.underflow);
}

int main(void)
{
    RUN_TEST(test_roundtrip_integers_big_endian);
    RUN_TEST(test_writer_overflow_is_sticky);
    RUN_TEST(test_reader_underflow_returns_zero_and_is_sticky);
    RUN_TEST(test_read_bytes_zero_fills_on_underflow);
    RUN_TEST(test_null_storage_behaves_as_empty);
    return TEST_SUMMARY();
}
