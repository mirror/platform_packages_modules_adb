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

#include <string>

// If an adb server uses ADB_LIBUSB_START_DETACHED, all devices started detached. But we need a way
// to tell if this setting should be overridden when a device is attached and then intentionally
// disconnected and then reconnected (which can happen via `adb reboot` or `adb root/unroot`).
namespace Detach {
void register_attach(const std::string& serial);
void register_detach(const std::string& serial);
bool start_detached(const std::string& serial, bool supports_detach);
}  // namespace Detach