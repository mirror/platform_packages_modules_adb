/*
 * Copyright (C) 2025 The Android Open Source Project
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

#include "sysdeps.h"
#include "transport.h"
#include "types.h"

#include <stdint.h>
#include <optional>
#include <string>

#include "libusb/libusb.h"

// Abstraction layer simplifying libusb_device management
struct LibUsbDevice {
  public:
    explicit LibUsbDevice(libusb_device* device);
    ~LibUsbDevice();

    // A device is not usable until Init has been called. All methods
    // in this class are undefined behavior if called prior to Init.
    bool Init();

    // Device must have been Opened prior to calling this method.
    // This method blocks until a packet is available on the USB.
    // Calling Close will make it return even if not packet was
    // read.
    bool Read(apacket* packet);

    // Device must have been Opened prior to calling this method.
    // This method blocks until the packet has been submitted to
    // the USB.
    bool Write(apacket* packet);

    // Reset the device. This will cause the OS to issue a disconnect
    // and the device will re-connect.
    void Reset();

    uint64_t NegotiatedSpeedMbps();
    uint64_t MaxSpeedMbps();

    // Device must have been opened prior to calling this method.
    // Find an adb interface is there is one and retrieve the endpoints.
    bool FindAdbInterface();

    // Return the Android serial or the OS serial is the Android serial
    // cannot be retrieved (likely device failed to open).
    std::string GetSerial();

    // Acquire all resources necessary for USB transfer.
    bool Open();

    // Release all resources necessary for USB transfer.
    bool Close();

    std::string GetAddress() const;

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