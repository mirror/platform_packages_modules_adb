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

#include <google/protobuf/text_format.h>
#include "adb_host.pb.h"
#include "adb_mdns.h"
#include "adb_trace.h"

struct MdnsTracker {
    explicit MdnsTracker(const MdnsTrackerOutputType type) : type_(type) {}
    asocket socket_;
    bool update_needed_ = false;
    MdnsTrackerOutputType type_;
};

// Not synchronized because all calls happen on fdevent thread
static std::list<MdnsTracker*> mdns_trackers [[clang::no_destroy]];

static std::string list_mdns(const MdnsTrackerOutputType type) {
    adb::proto::AdbServices services;

    auto discovered_services = mdns_get_all_discovered_services();
    VLOG(MDNS) << "Discovered services:" << discovered_services.size();

    for (auto& service : discovered_services) {
        adb::proto::MdnsService* s = nullptr;

        if (service.service_name == ADB_FULL_MDNS_SERVICE_TYPE(ADB_MDNS_SERVICE_TYPE)) {
            auto* tcp = services.add_tcp();
            s = tcp->mutable_service();
        } else if (service.service_name == ADB_FULL_MDNS_SERVICE_TYPE(ADB_MDNS_TLS_PAIRING_TYPE)) {
            auto* pair = services.add_pair();
            s = pair->mutable_service();
        } else if (service.service_name == ADB_FULL_MDNS_SERVICE_TYPE(ADB_MDNS_TLS_CONNECT_TYPE)) {
            auto* tls = services.add_tls();
            s = tls->mutable_service();
        } else {
            // WARNN
            continue;
        }
        s->set_service_name(service.instance_name);
        s->set_service_type(service.service_name);
        s->set_ipv4(service.v4_address_string());
        s->set_ipv6(service.v6_address_string());
        s->set_port(service.port);
    }
    VLOG(MDNS) << "Disco services:" << discovered_services.size();
    VLOG(MDNS) << "tpc services:" << services.tcp_size();
    VLOG(MDNS) << "pair services:" << services.pair_size();
    VLOG(MDNS) << "tls services:" << services.tls_size();

    std::string proto;
    if (type == MdnsTrackerOutputType::TEXT_PROTOBUF) {
        google::protobuf::TextFormat::PrintToString(services, &proto);
    } else {
        services.SerializeToString(&proto);
    }

    return proto;
}

static void mdns_tracker_close(asocket* socket) {
    auto* tracker = reinterpret_cast<MdnsTracker*>(socket);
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
    auto* tracker = reinterpret_cast<MdnsTracker*>(socket);

    // We want to send the device list when the tracker connects
    // for the first time, even if no update occurred.
    if (tracker->update_needed_) {
        tracker->update_needed_ = false;
        mdns_tracker_send(tracker, list_mdns(tracker->type_));
    }
}

asocket* create_mdns_tracker(MdnsTrackerOutputType type) {
    fdevent_check_looper();
    auto* tracker = new MdnsTracker(type);
    if (tracker == nullptr) {
        LOG(FATAL) << "cannot allocate mdns tracker";
    }

    VLOG(MDNS) << "mdns tracker p created";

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