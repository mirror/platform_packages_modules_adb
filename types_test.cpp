/*
 * Copyright (C) 2018 The Android Open Source Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "types.h"

#include <gtest/gtest.h>

#include <memory>
#include <type_traits>
#include <utility>

#include "adb_trace.h"
#include "apacket_reader.h"
#include "fdevent/fdevent_test.h"

static IOVector::block_type create_block(const std::string& string) {
    return IOVector::block_type(string.begin(), string.end());
}

static IOVector::block_type create_block(char value, size_t len) {
    auto block = IOVector::block_type();
    block.resize(len);

    static_assert(std::is_standard_layout<decltype(block)>());
    memset(&(block)[0], value, len);

    return block;
}

template <typename T>
static IOVector::block_type copy_block(const T& block) {
    auto copy = IOVector::block_type();
    copy.assign(block.begin(), block.end());
    return copy;
}

TEST(IOVector, empty) {
    // Empty IOVector.
    IOVector bc;
    CHECK_EQ(0ULL, bc.coalesce().size());
}

TEST(IOVector, move_constructor) {
    IOVector x;
    size_t xsize = x.coalesce().size();
    IOVector y(std::move(x));
    CHECK_EQ(xsize, y.coalesce().size());
}

TEST(IOVector, single_block) {
    // A single block.
    auto block = create_block('x', 100);
    IOVector bc;
    bc.append(copy_block(block));
    ASSERT_EQ(100ULL, bc.size());
    auto coalesced = bc.coalesce();
    ASSERT_EQ(block, coalesced);
}

TEST(IOVector, single_block_split) {
    // One block split.
    IOVector bc;
    bc.append(create_block("foobar"));
    IOVector foo = bc.take_front(3);
    ASSERT_EQ(3ULL, foo.size());
    ASSERT_EQ(3ULL, bc.size());
    ASSERT_EQ(create_block("foo"), foo.coalesce());
    ASSERT_EQ(create_block("bar"), bc.coalesce());
}

TEST(IOVector, aligned_split) {
    IOVector bc;
    bc.append(create_block("foo"));
    bc.append(create_block("bar"));
    bc.append(create_block("baz"));
    ASSERT_EQ(9ULL, bc.size());

    IOVector foo = bc.take_front(3);
    ASSERT_EQ(3ULL, foo.size());
    ASSERT_EQ(create_block("foo"), foo.coalesce());

    IOVector bar = bc.take_front(3);
    ASSERT_EQ(3ULL, bar.size());
    ASSERT_EQ(create_block("bar"), bar.coalesce());

    IOVector baz = bc.take_front(3);
    ASSERT_EQ(3ULL, baz.size());
    ASSERT_EQ(create_block("baz"), baz.coalesce());

    ASSERT_EQ(0ULL, bc.size());
}

TEST(IOVector, misaligned_split) {
    IOVector bc;
    bc.append(create_block("foo"));
    bc.append(create_block("bar"));
    bc.append(create_block("baz"));
    bc.append(create_block("qux"));
    bc.append(create_block("quux"));

    // Aligned left, misaligned right, across multiple blocks.
    IOVector foob = bc.take_front(4);
    ASSERT_EQ(4ULL, foob.size());
    ASSERT_EQ(create_block("foob"), foob.coalesce());

    // Misaligned left, misaligned right, in one block.
    IOVector a = bc.take_front(1);
    ASSERT_EQ(1ULL, a.size());
    ASSERT_EQ(create_block("a"), a.coalesce());

    // Misaligned left, misaligned right, across two blocks.
    IOVector rba = bc.take_front(3);
    ASSERT_EQ(3ULL, rba.size());
    ASSERT_EQ(create_block("rba"), rba.coalesce());

    // Misaligned left, misaligned right, across three blocks.
    IOVector zquxquu = bc.take_front(7);
    ASSERT_EQ(7ULL, zquxquu.size());
    ASSERT_EQ(create_block("zquxquu"), zquxquu.coalesce());

    ASSERT_EQ(1ULL, bc.size());
    ASSERT_EQ(create_block("x"), bc.coalesce());
}

TEST(IOVector, drop_front) {
    IOVector vec;

    vec.append(create_block('x', 2));
    vec.append(create_block('y', 1000));
    ASSERT_EQ(2U, vec.front_size());
    ASSERT_EQ(1002U, vec.size());

    vec.drop_front(1);
    ASSERT_EQ(1U, vec.front_size());
    ASSERT_EQ(1001U, vec.size());

    vec.drop_front(1);
    ASSERT_EQ(1000U, vec.front_size());
    ASSERT_EQ(1000U, vec.size());
}

TEST(IOVector, take_front) {
    IOVector vec;
    ASSERT_TRUE(vec.take_front(0).empty());

    vec.append(create_block('x', 2));
    ASSERT_EQ(2ULL, vec.size());

    ASSERT_EQ(1ULL, vec.take_front(1).size());
    ASSERT_EQ(1ULL, vec.size());

    ASSERT_EQ(1ULL, vec.take_front(1).size());
    ASSERT_EQ(0ULL, vec.size());
}

TEST(IOVector, trim_front) {
    IOVector vec;
    vec.append(create_block('x', 2));

    ASSERT_EQ(1ULL, vec.take_front(1).size());
    ASSERT_EQ(1ULL, vec.size());
    vec.trim_front();
    ASSERT_EQ(1ULL, vec.size());
}

class weak_ptr_test : public FdeventTest {};

struct Destructor : public enable_weak_from_this<Destructor> {
    Destructor(bool* destroyed) : destroyed_(destroyed) {}
    ~Destructor() { *destroyed_ = true; }

    bool* destroyed_;
};

TEST_F(weak_ptr_test, smoke) {
    PrepareThread();

    Destructor* destructor = nullptr;
    bool destroyed = false;
    std::optional<weak_ptr<Destructor>> p;

    fdevent_run_on_looper([&p, &destructor, &destroyed]() {
        destructor = new Destructor(&destroyed);
        p = destructor->weak();
        ASSERT_TRUE(p->get());

        p->reset();
        ASSERT_FALSE(p->get());

        p->reset(destructor);
        ASSERT_TRUE(p->get());
    });
    WaitForFdeventLoop();
    ASSERT_TRUE(destructor);
    ASSERT_FALSE(destroyed);

    destructor->schedule_deletion();
    WaitForFdeventLoop();

    ASSERT_TRUE(destroyed);
    fdevent_run_on_looper([&p]() {
        ASSERT_FALSE(p->get());
        p.reset();
    });

    TerminateThread();
}

TEST(APacketReader, initial_state) {
    APacketReader reader;
    auto packets = reader.get_packets();
    ASSERT_EQ(packets.size(), (size_t)0);
}

TEST(APacketReader, one_packet) {
    APacketReader reader;

    Block header(sizeof(amessage));
    amessage message;
    message.data_length = 1;
    memcpy(header.data(), (char*)&message, sizeof(message));
    reader.add_bytes(std::move(header));
    ASSERT_TRUE(header.remaining() == 0);

    Block payload(1);
    reader.add_bytes(std::move(payload));
    ASSERT_TRUE(payload.remaining() == 0);

    auto packets = reader.get_packets();
    ASSERT_EQ(packets.size(), (size_t)1);
}

TEST(APacketReader, no_payload) {
    APacketReader reader;

    Block header(sizeof(amessage));
    amessage message;
    message.data_length = 0;
    memcpy(header.data(), (char*)&message, sizeof(message));
    reader.add_bytes(std::move(header));
    ASSERT_TRUE(header.remaining() == 0);

    auto packets = reader.get_packets();
    ASSERT_EQ(packets.size(), (size_t)1);
}

TEST(APacketReader, payload_overflow) {
    APacketReader reader;

    Block header(sizeof(amessage));
    amessage message;
    message.data_length = 1;
    memcpy(header.data(), (char*)&message, sizeof(message));
    reader.add_bytes(std::move(header));
    ASSERT_TRUE(header.remaining() == 0);

    Block payload(10);
    reader.add_bytes(std::move(payload));
    ASSERT_TRUE(payload.remaining() == 0);

    auto packets = reader.get_packets();
    ASSERT_EQ(packets.size(), (size_t)1);
}

TEST(APacketReader, several_packets_sequence) {
    APacketReader reader;

    for (int i = 0; i < 10; i++) {
        Block header(sizeof(amessage));
        amessage message;
        message.data_length = 1;
        memcpy(header.data(), (char*)&message, sizeof(message));
        reader.add_bytes(std::move(header));
        ASSERT_TRUE(header.remaining() == 0);

        Block payload(1);
        reader.add_bytes(std::move(payload));
        ASSERT_TRUE(payload.remaining() == 0);
    }

    auto packets = reader.get_packets();

    ASSERT_EQ(packets.size(), (size_t)10);
}

TEST(APacketReader, split_header) {
    APacketReader reader;

    amessage message;
    message.data_length = 1;

    // Send first half of header
    Block header1(sizeof(amessage) / 2);
    memcpy(header1.data(), (char*)&message, sizeof(message) / 2);
    reader.add_bytes(std::move(header1));
    ASSERT_TRUE(header1.remaining() == 0);

    // Send second half of header
    Block header2(sizeof(amessage) / 2);
    header2.position(0);
    memcpy(header2.data(), ((char*)&message) + sizeof(amessage) / 2, sizeof(message) / 2);
    reader.add_bytes(std::move(header2));
    ASSERT_TRUE(header2.remaining() == 0);

    Block payload(1);
    reader.add_bytes(std::move(payload));
    ASSERT_TRUE(payload.remaining() == 0);

    auto packets = reader.get_packets();
    ASSERT_EQ(packets.size(), (size_t)1);
}

TEST(APacketReader, payload_and_next_header_merged) {
    APacketReader reader;

    Block header(sizeof(amessage));
    amessage message;
    message.data_length = 1;
    memcpy(header.data(), (char*)&message, sizeof(message));
    reader.add_bytes(std::move(header));
    ASSERT_TRUE(header.remaining() == 0);

    Block payload_and_header(25);
    message.data_length = 4;
    memcpy(payload_and_header.data() + 1, (char*)&message, sizeof(message));
    reader.add_bytes(std::move(payload_and_header));
    ASSERT_TRUE(payload_and_header.remaining() == 0);

    Block payload(4);
    reader.add_bytes(std::move(payload));
    ASSERT_TRUE(payload.remaining() == 0);

    auto packets = reader.get_packets();
    ASSERT_EQ(packets.size(), (size_t)2);
}

TEST(APacketReader, header_and_payload_merged) {
    APacketReader reader;
    amessage message;
    message.data_length = 10;

    for (int i = 0; i < 10; i++) {
        Block packet(sizeof(amessage) + 10);
        memcpy(packet.data(), (char*)&message, sizeof(message));
        reader.add_bytes(std::move(packet));
        ASSERT_TRUE(packet.remaining() == 0);
    }

    auto packets = reader.get_packets();
    ASSERT_EQ(packets.size(), (size_t)10);
}

TEST(APacketReader, two_packets_fully_merged) {
    adb_trace_enable(USB);
    APacketReader reader;
    amessage message;
    message.data_length = 10;

    Block packet((sizeof(amessage) + 10) * 2);
    memcpy(packet.data(), (char*)&message, sizeof(message));
    memcpy(packet.data() + sizeof(message) + 10, (char*)&message, sizeof(message));
    reader.add_bytes(std::move(packet));

    auto packets = reader.get_packets();
    ASSERT_EQ(packets.size(), (size_t)2);
}

TEST(APacketReader, fragmented_payload) {
    APacketReader reader;

    Block header(sizeof(amessage));
    amessage message;
    message.data_length = 10;
    memcpy(header.data(), (char*)&message, sizeof(message));
    reader.add_bytes(std::move(header));
    ASSERT_TRUE(header.remaining() == 0);

    Block payload1(6);
    reader.add_bytes(std::move(payload1));
    ASSERT_TRUE(payload1.remaining() == 0);

    Block payload2(4);
    reader.add_bytes(std::move(payload2));
    ASSERT_TRUE(payload2.remaining() == 0);

    auto packets = reader.get_packets();
    ASSERT_EQ(packets.size(), (size_t)1);
}

TEST(APacketReader, packet_one_byte_at_a_time) {
    APacketReader reader;
    amessage message;
    message.data_length = 10;

    for (size_t i = 0; i < sizeof(message); i++) {
        Block h(1);
        memcpy(h.data(), (char*)&message + i, 1);
        reader.add_bytes(std::move(h));
        ASSERT_TRUE(h.remaining() == 0);
    }

    Block payload(10);
    for (size_t i = 0; i < payload.size(); i++) {
        Block p(1);
        memcpy(p.data(), payload.data() + i, 1);
        reader.add_bytes(std::move(p));
        ASSERT_TRUE(p.remaining() == 0);
    }

    auto packets = reader.get_packets();
    ASSERT_EQ(packets.size(), (size_t)1);
}

TEST(APacketReader, empty_blocks_before_after_and_between) {
    APacketReader reader;

    Block empty(0);
    reader.add_bytes(std::move(empty));

    Block header(sizeof(amessage));
    amessage message;
    message.data_length = 1;
    memcpy(header.data(), (char*)&message, sizeof(message));
    reader.add_bytes(std::move(header));
    ASSERT_TRUE(header.remaining() == 0);

    empty.clear();
    empty.resize(0);
    reader.add_bytes(std::move(empty));

    Block payload(1);
    reader.add_bytes(std::move(payload));
    ASSERT_TRUE(payload.remaining() == 0);

    empty.clear();
    empty.resize(0);
    reader.add_bytes(std::move(empty));

    auto packets = reader.get_packets();
    ASSERT_EQ(packets.size(), (size_t)1);
}

// TODO: Add test checking FAST/SLOW path
