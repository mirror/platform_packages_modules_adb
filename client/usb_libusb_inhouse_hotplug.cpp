/*
 * Copyright (C) 2016 The Android Open Source Project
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

#include "usb_libusb_inhouse_hotplug.h"

#include <chrono>
#include <thread>
#include <unordered_map>

#include "adb_trace.h"
#include "client/usb_libusb_hotplug.h"

#include "libusb/libusb.h"

// We need to synchronize access to the list of known devices. It can be modified from both the
// monitoring thread but also LibUsbConnection threads (when they report being closed).
static std::mutex known_devices_mutex;
static std::unordered_map<uint64_t, libusb_device*> GUARDED_BY(known_devices_mutex) known_devices
        [[clang::no_destroy]];

static void inhouse_hotplug_scan() {
    VLOG(USB) << "inhouse USB scanning";
    std::lock_guard<std::mutex> lock(known_devices_mutex);
    // First retrieve all connected devices and detect new ones.
    libusb_device** devs = nullptr;
    libusb_get_device_list(nullptr, &devs);
    std::unordered_map<uint64_t, libusb_device*> current_devices;
    for (size_t i = 0; devs[i] != nullptr; i++) {
        libusb_device* dev = devs[i];
        auto session_id = LibUsbDevice::GenerateSessionId(dev);
        if (!known_devices.contains(session_id) && !current_devices.contains(session_id)) {
            hotplug_callback(nullptr, dev, LIBUSB_HOTPLUG_EVENT_DEVICE_ARRIVED, nullptr);
        }
        current_devices[session_id] = dev;
    }

    // Handle disconnected devices
    for (const auto& [session_id, dev] : known_devices) {
        if (!current_devices.contains(session_id)) {
            hotplug_callback(nullptr, dev, LIBUSB_HOTPLUG_EVENT_DEVICE_LEFT, nullptr);
        }
    }
    known_devices = std::move(current_devices);
    libusb_free_device_list(devs, 0);
}

void inhouse_hotplug_start_monitoring() {
    VLOG(USB) << "Starting in-house monitoring thread";
    std::thread([]() {
        while (true) {
            inhouse_hotplug_scan();
            std::this_thread::sleep_for(std::chrono::seconds(2));
        }
    }).detach();
}

// When a Windows machine goes to sleep it powers off all its USB host controllers to save
// energy. When the machine awakens, it powers them up which causes all the endpoints
// to be closed (which generates a read/write failure leading to us Close()ing the device). The
// USB device also briefly goes away and comes back with the exact same properties (including
// address). This makes in-house hotplug miss device reconnection upon wakeup. To solve that
// we remove ourselves from the set of known devices.
void inhouse_hotplug_report_error(const LibUsbConnection& connection) {
    if (libusb_has_capability(LIBUSB_CAP_HAS_HOTPLUG)) {
        return;
    }
    std::lock_guard<std::mutex> lock(known_devices_mutex);
    known_devices.erase(connection.GetSessionId());
}
