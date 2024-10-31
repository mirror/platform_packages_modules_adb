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

static std::unordered_set<std::string> attached [[clang::no_destroy]];

namespace Detach {
void register_attach(const std::string& serial) {
    attached.insert(serial);
}

void register_detach(const std::string& serial) {
    attached.erase(serial);
}

static bool is_attached(const std::string& serial) {
    return attached.contains(serial);
}

bool start_detached(const std::string& serial) {
    static const char* env = getenv("ADB_LIBUSB_START_DETACHED");
    static bool result = env && strcmp("1", env) == 0;
    return is_libusb_enabled() && result && !is_attached(serial);
}
}  // namespace Detach