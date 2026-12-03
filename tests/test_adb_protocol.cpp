#include <doctest.h>
#include "adb/adb_protocol.h"

TEST_CASE("ADB wire message layout and constants") {
    static_assert(sizeof(adb::Message) == 24);
    CHECK(adb::A_CNXN == adb::MkId('C', 'N', 'X', 'N'));
    CHECK(adb::A_OPEN == adb::MkId('O', 'P', 'E', 'N'));
    CHECK(adb::A_WRTE == adb::MkId('W', 'R', 'T', 'E'));
    CHECK(adb::A_CLSE == adb::MkId('C', 'L', 'S', 'E'));
}

TEST_CASE("ADB Checksum and MakeHeader") {
    const uint8_t payload[] = {1, 2, 3, 4};
    CHECK(adb::Checksum(payload, sizeof(payload)) == 10u);

    auto msg = adb::MakeHeader(adb::A_WRTE, 7, 9, payload, sizeof(payload));
    CHECK(msg.command == adb::A_WRTE);
    CHECK(msg.arg0 == 7u);
    CHECK(msg.arg1 == 9u);
    CHECK(msg.data_length == 4u);
    CHECK(msg.data_crc32 == 10u);
    CHECK(msg.magic == (adb::A_WRTE ^ 0xFFFFFFFFu));

    auto empty_msg = adb::MakeHeader(adb::A_OKAY, 1, 2, nullptr, 0);
    CHECK(empty_msg.data_length == 0u);
    CHECK(empty_msg.data_crc32 == 0u);
}
