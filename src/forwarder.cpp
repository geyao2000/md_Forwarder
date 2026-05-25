#include "udp_common.hpp"

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <iostream>
#include <string>
#include <vector>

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
        << "    UDP_FORWARDER_MCAST_GROUP=<multicast-ip> UDP_FORWARDER_MCAST_IFACE=<local-ip>\n";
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

    try {
        install_signal_handlers();

        int listen_fd = create_udp_bound_socket(listen_host, listen_port);

        const char* mcast_group_env = std::getenv("UDP_FORWARDER_MCAST_GROUP");
        const char* mcast_iface_env = std::getenv("UDP_FORWARDER_MCAST_IFACE");
        const std::string mcast_group = (mcast_group_env && mcast_group_env[0]) ? mcast_group_env : "";
        const std::string mcast_iface = (mcast_iface_env && mcast_iface_env[0]) ? mcast_iface_env : "";
        if (!mcast_group.empty() || !mcast_iface.empty()) {
            if (mcast_group.empty() || mcast_iface.empty()) {
                throw std::runtime_error(
                    "both UDP_FORWARDER_MCAST_GROUP and UDP_FORWARDER_MCAST_IFACE must be set together");
            }
            join_ipv4_multicast(listen_fd, mcast_group, mcast_iface);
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
        std::cout << std::endl;

        while (running()) {
            sockaddr_storage src_addr;
            socklen_t src_len = sizeof(src_addr);
            ssize_t n = ::recvfrom(listen_fd, buffer.data(), buffer.size(), 0,
                                   reinterpret_cast<sockaddr*>(&src_addr), &src_len);
            if (n < 0) {
                if (errno == EINTR) {
                    continue;
                }
                throw_system_error("recvfrom");
            }

            const auto t0 = std::chrono::steady_clock::now();
            bool dropped_any = false;
            for (size_t i = 0; i < destinations.size(); ++i) {
                bool dropped_this = false;
                bool ok = send_to_destination(destinations[i], buffer.data(), static_cast<size_t>(n), &dropped_this);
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
                          << " from=" << sockaddr_to_string(src_addr)
                          << " sz=" << n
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
        ::close(listen_fd);
        std::cout << "forwarder stopped, packets=" << packet_count;
        for (const Destination& d : destinations) {
            std::cout << " " << d.name
                      << "(sent=" << d.sent_packets
                      << ",drop=" << d.dropped_packets << ')';
        }
        std::cout << std::endl;
        return 0;
    }
    catch (const std::exception& ex) {
        std::cerr << "forwarder error: " << ex.what() << std::endl;
        return 1;
    }
}
