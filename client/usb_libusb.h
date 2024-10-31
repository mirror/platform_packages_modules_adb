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

#pragma once

#include "types.h"

#include "usb_libusb_device.h"

// Not about attach / detach
struct LibUsbConnection : Connection {
    explicit LibUsbConnection(std::unique_ptr<LibUsbDevice> device);

    ~LibUsbConnection() override;

    bool Write(std::unique_ptr<apacket> packet) override;

    bool Start() override;
    void Stop() override;
    bool DoTlsHandshake(RSA* key, std::string* auth_key) override;

    void Reset() override;

    uint64_t NegotiatedSpeedMbps() override;
    uint64_t MaxSpeedMbps() override;
    bool SupportsDetach() override;
    bool Attach(std::string* error) override;
    bool Detach(std::string* error) override;
    bool IsDetached();
    // Report an error condition to the transport system
    void ReportErrorToTransport(const std::string& error);

  private:
    // In detached mode:
    // - The read and write threads are not running.
    // - Exclusive resources of `underlying_` are released to allow other connections to use them.
    std::atomic<bool> detached_ = false;

    void HandleError(const std::string& reason);

    void StartReadThread() REQUIRES(mutex_);
    void StartWriteThread() REQUIRES(mutex_);
    bool started_ GUARDED_BY(mutex_) = false;
    bool stopped_ GUARDED_BY(mutex_) = false;

    std::unique_ptr<LibUsbDevice> device_;
    std::thread read_thread_ GUARDED_BY(mutex_);
    std::thread write_thread_ GUARDED_BY(mutex_);

    std::deque<std::unique_ptr<apacket>> write_queue_ GUARDED_BY(mutex_);
    std::mutex mutex_;
    std::condition_variable cv_;

    std::once_flag error_flag_;
};