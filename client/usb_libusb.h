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

#pragma once

#include "transport.h"
#include "types.h"

#include <stdint.h>
#include <optional>
#include <string>

#include "libusb/libusb.h"

struct LibusbConnection : public BlockingConnection {
  public:
    LibusbConnection(libusb_device* device);
    ~LibusbConnection();

    bool Init();

    bool Read(apacket* packet) override;
    bool Write(apacket* packet) override;
    bool DoTlsHandshake(RSA* key, std::string* auth_key) override;

    void Close() override;
    void Reset() override;

    uint64_t NegotiatedSpeedMbps() override;
    uint64_t MaxSpeedMbps() override;

    std::string GetAddress() const;

    bool FindAdbInterface();

    std::string GetSerial() {
        if (serial_.empty()) {
            return GetAddress();
        } else {
            return serial_;
        }
    }

    bool SupportsDetach() override;
    bool Attach(std::string* error) override;
    bool Detach(std::string* error) override;

  private:
    std::optional<libusb_device_descriptor> GetDeviceDescriptor();

    bool ClaimInterface();
    void ReleaseInterface();

    bool OpenDeviceHandle();
    void CloseDeviceHandle();

    void CloseDevice();
    std::string GetDeviceAddress();
    bool RetrieveSerial();
    void RetrieveSpeeds();

    libusb_device* device_ = nullptr;
    libusb_device_handle* device_handle_ = nullptr;
    std::string device_address_{};
    std::string serial_{};

    // The mask used to determine if we should send a Zero Length Packet
    int zlp_mask_{};
    int out_endpoint_size_{};

    int interface_num_ = 0;
    unsigned char write_endpoint_{};
    unsigned char read_endpoint_{};
    std::atomic<bool> interface_claimed_ = false;

    uint64_t negotiated_speed_{};
    uint64_t max_speed_{};
};