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

#include "mdns_tracker.h"

#include <list>
#include <string>

#include "adb_trace.h"
#include <google/protobuf/text_format.h>
#include "adb_host.pb.h"

struct MdnsTracker {
    explicit MdnsTracker(MdnsTrackerOutputType type) : type_(type) {
    }
    asocket socket_;
    bool update_needed_ = false;
    MdnsTrackerOutputType type_;
};

// Not synchronized because all calls happen on fdevent thread
static std::list<MdnsTracker*> mdns_trackers [[clang::no_destroy]];

static std::string list_mdns(MdnsTrackerOutputType type) {
    adb::proto::AdbServices services;
//    for (const auto& t : sorted_transport_list) {
//        auto* device = devices.add_device();
//        device->set_serial(t->serial.c_str());
//        device->set_connection_type(t->type == kTransportUsb ? adb::proto::ConnectionType::USB
//                                                             : adb::proto::ConnectionType::SOCKET);
//        device->set_state(adbStateFromProto(t->GetConnectionState()));
//        device->set_bus_address(sanitize(t->devpath, false));
//        device->set_product(sanitize(t->product, false));
//        device->set_model(sanitize(t->model, true));
//        device->set_device(sanitize(t->device, false));
//        device->set_negotiated_speed(t->connection()->NegotiatedSpeedMbps());
//        device->set_max_speed(t->connection()->MaxSpeedMbps());
//        device->set_transport_id(t->id);
//    }

    auto* tcp = services.add_tcp();
    tcp->mutable_service()->set_service_name("FAB");
    tcp = services.add_tcp();
    tcp->mutable_service()->set_service_name("AURE");

    auto* tls = services.add_tls();
    tls->mutable_service()->set_service_name("ALAIN");
    tls = services.add_tls();
    tls->mutable_service()->set_service_name("MARIE");

    auto* pair = services.add_pair();
    pair->mutable_service()->set_service_name("CLAIRE");
    pair = services.add_pair();
    pair->mutable_service()->set_service_name("HENRI");

    std::string proto;
    if (type == MdnsTrackerOutputType::TEXT_PROTOBUF) {
        google::protobuf::TextFormat::PrintToString(services, &proto);
    } else {
        services.SerializeToString(&proto);
    }

    return proto;
}

static void mdns_tracker_close(asocket* socket) {
    MdnsTracker* tracker = (MdnsTracker*)socket;
    asocket* peer = socket->peer;

    VLOG(MDNS) << "mdns tracker removed";
    if (peer) {
        peer->peer = nullptr;
        peer->close(peer);
    }
    mdns_trackers.remove(tracker);
    delete tracker;
}

static int device_tracker_enqueue(asocket* socket, apacket::payload_type) {
    /* you can't read from a device tracker, close immediately */
    mdns_tracker_close(socket);
    return -1;
}

static int mdns_tracker_send(MdnsTracker* tracker, const std::string& string) {
    fdevent_check_looper();
    asocket* peer = tracker->socket_.peer;

    apacket::payload_type data;
    data.resize(4 + string.size());
    char buf[5];
    snprintf(buf, sizeof(buf), "%04x", static_cast<int>(string.size()));
    memcpy(&data[0], buf, 4);
    memcpy(&data[4], string.data(), string.size());
    return peer->enqueue(peer, std::move(data));
}

static void mdns_tracker_ready(asocket* socket) {
    MdnsTracker* tracker = reinterpret_cast<MdnsTracker*>(socket);

    // We want to send the device list when the tracker connects
    // for the first time, even if no update occurred.
    if (tracker->update_needed_) {
        tracker->update_needed_ = false;
        mdns_tracker_send(tracker, list_mdns(tracker->type_));
    }
}

asocket* create_mdns_tracker(MdnsTrackerOutputType type) {
    fdevent_check_looper();
    MdnsTracker* tracker = new MdnsTracker(type);
    if (tracker == nullptr) {
        LOG(FATAL) << "cannot allocate mdns tracker";
    }

    VLOG(MDNS) <<  "mdns tracker p created";

    tracker->socket_.enqueue = device_tracker_enqueue;
    tracker->socket_.ready = mdns_tracker_ready;
    tracker->socket_.close = mdns_tracker_close;
    tracker->update_needed_ = true;

    mdns_trackers.emplace_back(tracker);
    return &tracker->socket_;
}

void update_mdns_trackers() {
    fdevent_run_on_looper([=]() {
        for (MdnsTracker* tracker : mdns_trackers) {
             mdns_tracker_send(tracker, list_mdns(tracker->type_));
        }
    });
}