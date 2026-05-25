#include "udp_common.hpp"
#include "shm_ring.hpp"

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <limits>
#include <iostream>
#include <string>
#include <vector>

#ifndef MD_FORWARDER_HAS_EXANIC
#define MD_FORWARDER_HAS_EXANIC 0
#endif

#if MD_FORWARDER_HAS_EXANIC
#include <exanic/exanic.h>
#include <exanic/fifo_rx.h>
#endif

using namespace udp_proto;

namespace {

struct Destination {
    std::string name;
    std::string host;
    std::string port;
    sockaddr_storage addr;
    socklen_t addr_len = 0;
    int fd = -1;
    bool low_priority_best_effort = false;
    std::uint64_t sent_packets = 0;
    std::uint64_t dropped_packets = 0;
};

struct E2EHeader {
    char magic[4];
    std::uint64_t send_realtime_ns;
};

enum CffexMdMode {
    CFFEX_MD_UDP = 0,
    CFFEX_MD_EXANIC_ONLY = 1,
    CFFEX_MD_AUTO = 2,
};

int cffex_md_mode_from_env() {
    const char* m = std::getenv("GBOND_CFFEX_MD");
    if (m && std::string(m) == "udp") {
        return CFFEX_MD_UDP;
    }
    if (m && std::string(m) == "exanic") {
        return CFFEX_MD_EXANIC_ONLY;
    }
    return CFFEX_MD_AUTO;
}

std::string getenv_or_empty(const char* key) {
    const char* v = std::getenv(key);
    return (v && v[0]) ? v : "";
}

std::uint64_t realtime_now_ns() {
    struct timespec ts;
    ::clock_gettime(CLOCK_REALTIME, &ts);
    return static_cast<std::uint64_t>(ts.tv_sec) * 1000000000ull
         + static_cast<std::uint64_t>(ts.tv_nsec);
}

#if MD_FORWARDER_HAS_EXANIC
struct ExanicRxContext {
    exanic* handle = nullptr;
    exanic_rx_t* rx = nullptr;
};

bool try_init_exanic(const std::string& dev, int port, ExanicRxContext* ctx) {
    if (!ctx) {
        return false;
    }
    ctx->handle = exanic_acquire_handle(dev.c_str());
    if (!ctx->handle) {
        std::cerr << "exanic_acquire_handle(" << dev << "): "
                  << exanic_get_last_error() << std::endl;
        return false;
    }
    ctx->rx = exanic_acquire_rx_buffer(ctx->handle, port, 0);
    if (!ctx->rx) {
        std::cerr << "exanic_acquire_rx_buffer(" << dev << ',' << port << "): "
                  << exanic_get_last_error() << std::endl;
        exanic_release_handle(ctx->handle);
        ctx->handle = nullptr;
        return false;
    }
    return true;
}

void release_exanic(ExanicRxContext* ctx) {
    if (!ctx) {
        return;
    }
    if (ctx->rx) {
        exanic_release_rx_buffer(ctx->rx);
        ctx->rx = nullptr;
    }
    if (ctx->handle) {
        exanic_release_handle(ctx->handle);
        ctx->handle = nullptr;
    }
}

bool exanic_frame_to_udp_payload(const char* frame,
                                 size_t frame_len,
                                 int expected_dst_port,
                                 std::vector<char>* out_payload) {
    if (!frame || !out_payload) {
        return false;
    }
    if (frame_len <= 42) {
        return false;
    }
    const unsigned char* p = reinterpret_cast<const unsigned char*>(frame);
    if (p[23] != 0x11) {
        return false;
    }
    const int dst_port = (static_cast<int>(p[36]) << 8) | static_cast<int>(p[37]);
    if (dst_port != expected_dst_port) {
        return false;
    }

    const size_t payload_offset = 42;
    const size_t payload_len = frame_len - payload_offset;
    out_payload->assign(frame + payload_offset, frame + payload_offset + payload_len);
    return true;
}
#endif

void usage(const char* argv0) {
    std::cerr
        << "Usage: " << argv0
        << " <listen_host> <listen_port> <trade_host> <trade_port> [dump_host dump_port] [remote_host remote_port]\n"
        << "Example: " << argv0 << " 0.0.0.0 10000 127.0.0.1 10001\n"
        << "Example: " << argv0 << " 0.0.0.0 10000 127.0.0.1 10001 127.0.0.1 10002\n"
        << "Example: " << argv0 << " 0.0.0.0 10000 127.0.0.1 10001 127.0.0.1 10002 10.10.10.20 10003\n"
        << "Notes:\n"
        << "  - trade target is highest priority and always sent first\n"
        << "  - dump/remote targets are best-effort (non-blocking send, drop on backpressure)\n"
        << "  - optional multicast join via env:\n"
        << "    GBOND_CFFEX_MD=udp|exanic|auto (default auto)\n"
        << "    GBOND_CFFEX_MCAST_GROUP=<multicast-ip> GBOND_CFFEX_MCAST_IFACE=<local-ip>\n";
}

Destination make_destination(const std::string& name,
                             const std::string& host,
                             const std::string& port,
                             bool low_priority_best_effort) {
    Destination d;
    d.name = name;
    d.host = host;
    d.port = port;
    d.addr = resolve_address(host, port, false, &d.addr_len);
    d.fd = ::socket(d.addr.ss_family, SOCK_DGRAM, 0);
    if (d.fd < 0) {
        throw_system_error("socket(" + name + ")");
    }
    d.low_priority_best_effort = low_priority_best_effort;
    return d;
}

bool send_to_destination(Destination& d,
                         const char* data,
                         size_t len,
                         bool* dropped_due_to_backpressure) {
    int flags = d.low_priority_best_effort ? MSG_DONTWAIT : 0;
    ssize_t sent = ::sendto(d.fd, data, len, flags,
                            reinterpret_cast<sockaddr*>(&d.addr), d.addr_len);
    if (sent >= 0) {
        ++d.sent_packets;
        return true;
    }

    if (d.low_priority_best_effort
        && (errno == EAGAIN || errno == EWOULDBLOCK || errno == ENOBUFS)) {
        ++d.dropped_packets;
        if (dropped_due_to_backpressure) {
            *dropped_due_to_backpressure = true;
        }
        return false;
    }

    throw_system_error("sendto(" + d.name + ")");
    return false;
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 5 && argc != 7 && argc != 9) {
        usage(argv[0]);
        return 1;
    }

    const std::string listen_host = argv[1];
    const std::string listen_port = argv[2];
    const std::string trade_host = argv[3];
    const std::string trade_port = argv[4];
    const int listen_port_number = parse_port(listen_port);

    try {
        install_signal_handlers();

        const int md_mode = cffex_md_mode_from_env();
        const std::string exanic_dev = getenv_or_empty("GBOND_CFFEX_EXANIC_DEV");
        const std::string exanic_port = getenv_or_empty("GBOND_CFFEX_EXANIC_PORT");

        bool use_exanic = false;
#if MD_FORWARDER_HAS_EXANIC
        ExanicRxContext exanic_ctx;
        int ex_port = exanic_port.empty() ? 1 : std::atoi(exanic_port.c_str());
        std::string ex_dev = exanic_dev.empty() ? "exanic0" : exanic_dev;
        if (md_mode == CFFEX_MD_EXANIC_ONLY) {
            if (!try_init_exanic(ex_dev, ex_port, &exanic_ctx)) {
                throw std::runtime_error("GBOND_CFFEX_MD=exanic but ExaNIC init failed");
            }
            use_exanic = true;
        } else if (md_mode == CFFEX_MD_AUTO) {
            if (try_init_exanic(ex_dev, ex_port, &exanic_ctx)) {
                use_exanic = true;
                std::cerr << "forwarder: using ExaNIC " << ex_dev << ':' << ex_port << std::endl;
            } else {
                std::cerr << "forwarder: ExaNIC unavailable, fallback to UDP" << std::endl;
            }
        }
#else
        if (md_mode == CFFEX_MD_EXANIC_ONLY) {
            throw std::runtime_error("GBOND_CFFEX_MD=exanic but forwarder is built without ExaNIC support");
        }
        if (md_mode == CFFEX_MD_AUTO) {
            std::cerr << "forwarder: GBOND_CFFEX_MD=auto, using UDP path"
                      << " (build has no ExaNIC support)" << std::endl;
        }
#endif

        int listen_fd = -1;

        std::string mcast_group = getenv_or_empty("GBOND_CFFEX_MCAST_GROUP");
        std::string mcast_iface = getenv_or_empty("GBOND_CFFEX_MCAST_IFACE");
        if (mcast_group.empty()) {
            mcast_group = getenv_or_empty("UDP_FORWARDER_MCAST_GROUP");
        }
        if (mcast_iface.empty()) {
            mcast_iface = getenv_or_empty("UDP_FORWARDER_MCAST_IFACE");
        }
        if (!use_exanic) {
            listen_fd = create_udp_bound_socket(listen_host, listen_port);
            if (!mcast_group.empty() || !mcast_iface.empty()) {
                if (mcast_group.empty() || mcast_iface.empty()) {
                    throw std::runtime_error(
                        "both GBOND_CFFEX_MCAST_GROUP and GBOND_CFFEX_MCAST_IFACE must be set together");
                }
                join_ipv4_multicast(listen_fd, mcast_group, mcast_iface);
            }
        }

        std::vector<Destination> destinations;
        destinations.push_back(make_destination("trade", trade_host, trade_port, false));
        if (argc >= 7) {
            destinations.push_back(make_destination("dump", argv[5], argv[6], true));
        }
        if (argc >= 9) {
            destinations.push_back(make_destination("remote", argv[7], argv[8], true));
        }

        std::vector<char> buffer(65535);
        std::vector<char> exanic_payload;
        std::vector<char> tagged_buffer;
        const bool e2e_tag_enabled = getenv_or_empty("MD_FORWARDER_E2E_ENABLE") == "1";
        const bool shm_enable = getenv_or_empty("MD_FORWARDER_SHM_ENABLE") == "1";
        const std::string shm_name = getenv_or_empty("MD_FORWARDER_SHM_NAME").empty()
            ? "/mdfwd_ring0"
            : getenv_or_empty("MD_FORWARDER_SHM_NAME");
        md_forwarder::shm::MappedRing mapped_ring;
        mapped_ring.fd = -1;
        mapped_ring.ring = nullptr;
        std::uint64_t shm_published = 0;
        std::uint64_t shm_truncated = 0;
        if (shm_enable) {
            mapped_ring = md_forwarder::shm::map_ring_rw(shm_name, true);
        }
        std::uint64_t packet_count = 0;
        std::uint64_t interval_packets = 0;
        std::uint64_t interval_latency_ns_sum = 0;
        std::uint64_t interval_latency_ns_min = std::numeric_limits<std::uint64_t>::max();
        std::uint64_t interval_latency_ns_max = 0;
        auto stats_last_ts = std::chrono::steady_clock::now();

        std::cout << "forwarder listen=" << listen_host << ':' << listen_port;
        for (size_t i = 0; i < destinations.size(); ++i) {
            const Destination& d = destinations[i];
            std::cout << ((i == 0) ? " -> " : " , ")
                      << d.name << '=' << d.host << ':' << d.port;
        }
        if (!mcast_group.empty()) {
            std::cout << " mcast_group=" << mcast_group
                      << " mcast_iface=" << mcast_iface;
        }
        std::cout << " rx_mode=" << (use_exanic ? "exanic" : "udp");
        if (!exanic_dev.empty() || !exanic_port.empty()) {
            std::cout << " exanic=" << (exanic_dev.empty() ? "exanic0" : exanic_dev)
                      << ':' << (exanic_port.empty() ? "1" : exanic_port);
        }
        std::cout << " e2e_tag=" << (e2e_tag_enabled ? 1 : 0);
        std::cout << " shm=" << (shm_enable ? shm_name : std::string("0"));
        std::cout << std::endl;

        while (running()) {
            sockaddr_storage src_addr;
            socklen_t src_len = sizeof(src_addr);
            ssize_t n = 0;
            const char* send_data = nullptr;
            size_t send_len = 0;

            if (use_exanic) {
#if MD_FORWARDER_HAS_EXANIC
                char frame[2048];
                exanic_cycles32_t ts = 0;
                n = exanic_receive_frame(exanic_ctx.rx, frame, sizeof(frame), &ts);
                if (n <= 0) {
                    continue;
                }
                if (!exanic_frame_to_udp_payload(frame,
                                                 static_cast<size_t>(n),
                                                 listen_port_number,
                                                 &exanic_payload)) {
                    continue;
                }
                send_data = exanic_payload.data();
                send_len = exanic_payload.size();
#endif
            } else {
                n = ::recvfrom(listen_fd, buffer.data(), buffer.size(), 0,
                               reinterpret_cast<sockaddr*>(&src_addr), &src_len);
                if (n < 0) {
                    if (errno == EINTR) {
                        continue;
                    }
                    throw_system_error("recvfrom");
                }
                send_data = buffer.data();
                send_len = static_cast<size_t>(n);
            }

            if (e2e_tag_enabled) {
                E2EHeader hdr;
                std::memcpy(hdr.magic, "E2E1", 4);
                hdr.send_realtime_ns = realtime_now_ns();
                tagged_buffer.resize(sizeof(hdr) + send_len);
                std::memcpy(tagged_buffer.data(), &hdr, sizeof(hdr));
                std::memcpy(tagged_buffer.data() + sizeof(hdr), send_data, send_len);
                send_data = tagged_buffer.data();
                send_len = tagged_buffer.size();
            }

            if (mapped_ring.ring) {
                bool truncated = false;
                if (md_forwarder::shm::publish(mapped_ring.ring,
                                               send_data,
                                               send_len,
                                               realtime_now_ns(),
                                               &truncated)) {
                    ++shm_published;
                    if (truncated) {
                        ++shm_truncated;
                    }
                }
            }

            const auto t0 = std::chrono::steady_clock::now();
            bool dropped_any = false;
            for (size_t i = 0; i < destinations.size(); ++i) {
                bool dropped_this = false;
                bool ok = send_to_destination(destinations[i], send_data, send_len, &dropped_this);
                if (!ok && dropped_this) {
                    dropped_any = true;
                }
            }
            const auto t1 = std::chrono::steady_clock::now();
            const std::uint64_t latency_ns =
                static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count());

            ++packet_count;
            ++interval_packets;
            interval_latency_ns_sum += latency_ns;
            if (latency_ns < interval_latency_ns_min) {
                interval_latency_ns_min = latency_ns;
            }
            if (latency_ns > interval_latency_ns_max) {
                interval_latency_ns_max = latency_ns;
            }

            const auto now = std::chrono::steady_clock::now();
            if (now - stats_last_ts >= std::chrono::seconds(1)) {
                const double avg_ns = (interval_packets == 0)
                    ? 0.0
                    : static_cast<double>(interval_latency_ns_sum) / static_cast<double>(interval_packets);
                std::cout << "forwarder stats total=" << packet_count
                          << " interval_pkts=" << interval_packets
                          << " from=" << (use_exanic ? std::string("exanic") : sockaddr_to_string(src_addr))
                          << " sz=" << send_len
                          << " lowprio_drop_now=" << (dropped_any ? 1 : 0)
                          << " fwd_ns(min/avg/max)="
                          << ((interval_packets == 0) ? 0 : interval_latency_ns_min)
                          << '/'
                          << static_cast<std::uint64_t>(avg_ns)
                          << '/'
                          << interval_latency_ns_max;

                for (const Destination& d : destinations) {
                    std::cout << " " << d.name
                              << "(sent=" << d.sent_packets
                              << ",drop=" << d.dropped_packets << ')';
                }
                if (mapped_ring.ring) {
                    std::cout << " shm(pub=" << shm_published
                              << ",trunc=" << shm_truncated << ')';
                }

                std::cout << std::endl;
                stats_last_ts = now;
                interval_packets = 0;
                interval_latency_ns_sum = 0;
                interval_latency_ns_min = std::numeric_limits<std::uint64_t>::max();
                interval_latency_ns_max = 0;
            }
        }

        for (size_t i = 0; i < destinations.size(); ++i) {
            if (destinations[i].fd >= 0) {
                ::close(destinations[i].fd);
            }
        }
        if (listen_fd >= 0) {
            ::close(listen_fd);
        }
#if MD_FORWARDER_HAS_EXANIC
        if (use_exanic) {
            release_exanic(&exanic_ctx);
        }
#endif
        if (mapped_ring.ring || mapped_ring.fd >= 0) {
            md_forwarder::shm::unmap_ring(&mapped_ring);
        }
        std::cout << "forwarder stopped, packets=" << packet_count;
        for (const Destination& d : destinations) {
            std::cout << " " << d.name
                      << "(sent=" << d.sent_packets
                      << ",drop=" << d.dropped_packets << ')';
        }
        if (shm_enable) {
            std::cout << " shm(pub=" << shm_published
                      << ",trunc=" << shm_truncated << ')';
        }
        std::cout << std::endl;
        return 0;
    }
    catch (const std::exception& ex) {
        std::cerr << "forwarder error: " << ex.what() << std::endl;
        return 1;
    }
}
