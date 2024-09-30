/*
 * Copyright (C) 2024 The Android Open Source Project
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

#include <memory>
#include <vector>

#include "types.h"

// A class able to read USB inbound block even if packet header and packet payload
// have been merged into a single USB transfer.
class APacketReader {
  public:
    APacketReader();
    ~APacketReader() = default;

    // Detect if this reader was able to use std::move (fast) or had to memcpy the payload (slow).
    enum AddResult { OK, ERROR, OK_FAST_PATH, OK_SLOW_PATH };

    AddResult add_bytes(Block&& block) noexcept;

    // Returns all packets parsed sofar and clear the internal copy of these apackets.
    // Caller owns the apackets and is responsible for freeing them.
    std::vector<std::unique_ptr<apacket>> get_packets() noexcept;

    // Clear blocks so we can start parsing the next packet.
    void prepare_for_next_packet();

  private:
    void add_packet(std::unique_ptr<apacket> packet);
    Block header_{sizeof(amessage)};
    std::unique_ptr<apacket> packet_;
    std::vector<std::unique_ptr<apacket>> packets_;
};