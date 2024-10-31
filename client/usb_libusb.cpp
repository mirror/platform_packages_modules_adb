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

#include "usb_libusb.h"

#include "android-base/logging.h"
#include "usb.h"

using namespace std::chrono_literals;

using android::base::ScopedLockAssertion;

#if ADB_HOST
static bool usb_devices_start_detached() {
    static const char* env = getenv("ADB_LIBUSB_START_DETACHED");
    static bool result = env && strcmp("1", env) == 0;
    return is_libusb_enabled() && result;
}
#endif

LibUsbConnection::LibUsbConnection(std::unique_ptr<LibUsbDevice> device)
    : device_(std::move(device)) {
    detached_ = usb_devices_start_detached();
}

LibUsbConnection::~LibUsbConnection() {
    LOG(INFO) << "LibUsbConnection(" << Serial() << "): destructing";
    Stop();
}

void LibUsbConnection::ReportErrorToTransport(const std::string& reason) {
    VLOG(TRANSPORT) << "LibUsbConnection::HandleError : '" << reason << "'";
    std::call_once(this->error_flag_, [this, reason]() { transport_->HandleError(reason); });
}

void LibUsbConnection::HandleError(const std::string& reason) {
    // This is called when:
    // - The read  thread exits.
    // - The write thread exits.
    // - Stop() is called.
    // But if the connection is detached, we should not report an error condition to the transport
    // layer. If a connection is detached it has merely been requested to stop transmitting and
    // release its resources.
    if (detached_) {
        VLOG(TRANSPORT) << "Not reporting error '" << reason << "' because device "
                        << transport_->serial << " is detached";
        return;
    }

    ReportErrorToTransport(reason);
}

bool LibUsbConnection::Start() {
    VLOG(TRANSPORT) << "LibUsbConnection::Start()";
    std::lock_guard<std::mutex> lock(mutex_);
    if (started_) {
        VLOG(TRANSPORT) << "LibUsbConnection(" << Serial() << "): already started";
    }

    StartReadThread();
    StartWriteThread();

    started_ = true;
    stopped_ = false;
    return true;
}

void LibUsbConnection::StartReadThread() {
    read_thread_ = std::thread([this]() {
        LOG(INFO) << Serial() << ": read thread spawning";
        while (true) {
            auto packet = std::make_unique<apacket>();
            if (!device_->Read(packet.get())) {
                PLOG(INFO) << Serial() << ": read failed";
                break;
            }

            bool got_stls_cmd = false;
            if (packet->msg.command == A_STLS) {
                got_stls_cmd = true;
            }

            transport_->HandleRead(std::move(packet));

            // If we received the STLS packet, we are about to perform the TLS
            // handshake. So this read thread must stop and resume after the
            // handshake completes otherwise this will interfere in the process.
            if (got_stls_cmd) {
                LOG(INFO) << Serial() << ": Received STLS packet. Stopping read thread.";
                break;
            }
        }
        HandleError("read thread stopped");
    });
}

void LibUsbConnection::StartWriteThread() {
    write_thread_ = std::thread([this]() {
        LOG(INFO) << Serial() << ": write thread spawning";
        while (true) {
            std::unique_lock<std::mutex> lock(mutex_);
            ScopedLockAssertion assume_locked(mutex_);
            cv_.wait(lock, [this]() REQUIRES(mutex_) {
                return this->stopped_ || !this->write_queue_.empty();
            });

            if (this->stopped_) {
                break;
            }

            std::unique_ptr<apacket> packet = std::move(this->write_queue_.front());
            this->write_queue_.pop_front();
            lock.unlock();

            if (!this->device_->Write(packet.get())) {
                break;
            }
        }
        HandleError("write thread stopped");
    });
}

bool LibUsbConnection::DoTlsHandshake(RSA* key, std::string* auth_key) {
    LOG(WARNING) << "TlsHandshake is not supported by libusb backen";
    return false;
}

void LibUsbConnection::Reset() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!started_) {
            LOG(INFO) << "LibUsbConnection(" << Serial() << "): not started";
            return;
        }

        if (stopped_) {
            LOG(INFO) << "LibUsbConnection(" << Serial() << "): already stopped";
            return;
        }
    }

    LOG(INFO) << "LibUsbConnection(" << Serial() << "): resetting";
    this->device_->Reset();
    Stop();
}

void LibUsbConnection::Stop() {
    {
        std::lock_guard<std::mutex> lock(mutex_);

        if (!started_) {
            LOG(INFO) << "LibUsbConnection(" << Serial() << ") Stop: not started";
            return;
        }

        if (stopped_) {
            LOG(INFO) << "LibUsbConnection(" << Serial() << ") Stop: already stopped";
            return;
        }

        stopped_ = true;
        started_ = false;
    }

    LOG(INFO) << "LibUsbConnection(" << Serial() << "): stopping";

    this->device_->Close();
    this->cv_.notify_one();

    // Move the threads out into locals with the lock taken, and then unlock to let them exit.
    std::thread read_thread;
    std::thread write_thread;

    {
        std::lock_guard<std::mutex> lock(mutex_);
        read_thread = std::move(read_thread_);
        write_thread = std::move(write_thread_);
    }

    read_thread.join();
    write_thread.join();

    HandleError("Stop requested");
    {
        std::lock_guard<std::mutex> lock(mutex_);
        write_queue_.clear();
    }
}

bool LibUsbConnection::Write(std::unique_ptr<apacket> packet) {
    {
        std::lock_guard<std::mutex> lock(this->mutex_);
        write_queue_.emplace_back(std::move(packet));
    }

    cv_.notify_one();
    return true;
}

uint64_t LibUsbConnection::NegotiatedSpeedMbps() {
    return device_->NegotiatedSpeedMbps();
}

uint64_t LibUsbConnection::MaxSpeedMbps() {
    return device_->MaxSpeedMbps();
}

bool LibUsbConnection::SupportsDetach() {
    return true;
}

bool LibUsbConnection::Attach(std::string* error) {
    VLOG(TRANSPORT) << "LibUsbConnection::Attach";

    // TODO user error?

    if (!detached_) {
        VLOG(TRANSPORT) << "Already attached";
        return true;
    }

    detached_ = false;

    if (!device_->Open()) {
        return false;
    }

    Start();
    return true;
}

bool LibUsbConnection::Detach(std::string* error) {
    VLOG(TRANSPORT) << "LibUsbConnection::Detach";
    // TODO user error?

    if (detached_) {
        VLOG(TRANSPORT) << "Already detached";
        return true;
    }

    detached_ = true;
    Stop();
    device_->Close();
    return true;
}

bool LibUsbConnection::IsDetached() {
    return detached_;
}