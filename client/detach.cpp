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

#include "detach.h"

#include <unordered_set>

#include "usb.h"

// Stores serial numbers of all devices which have been attached.
// Entries are cleared when a device is detached.
static std::unordered_set<std::string> attached_devices [[clang::no_destroy]];

namespace Detach {
void register_attach(const std::string& serial) {
    attached_devices.insert(serial);
}

void register_detach(const std::string& serial) {
    attached_devices.erase(serial);
}

static bool is_attached(const std::string& serial) {
    return attached_devices.contains(serial);
}

bool start_detached(const std::string& serial, bool supports_detach) {
    if (!supports_detach) {
        return false;
    }
    static const char* env = getenv("ADB_LIBUSB_START_DETACHED");
    static bool should_start_detached = env && strcmp("1", env) == 0;
    return should_start_detached && !is_attached(serial);
}
}  // namespace Detach