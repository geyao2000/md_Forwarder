#include "udp_common.hpp"

#include <chrono>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <cctype>
#include <sstream>
#include <string>
#include <vector>

using namespace udp_proto;

namespace {

void usage(const char* argv0) {
    std::cerr << "Usage: " << argv0 << " <bind_host> <bind_port> [filter]\n"
              << "Example: " << argv0 << " 0.0.0.0 10001 TL2609\n"
              << "If filter is omitted, TL2609 is used.\n";
}

std::string hex_prefix(const char* data, size_t len, size_t max_bytes = 16) {
    std::ostringstream oss;
    oss << std::hex << std::setfill('0');
    size_t n = len < max_bytes ? len : max_bytes;
    for (size_t i = 0; i < n; ++i) {
        oss << std::setw(2) << (static_cast<unsigned int>(static_cast<unsigned char>(data[i])));
        if (i + 1 != n) {
            oss << ' ';
        }
    }
    return oss.str();
}

std::string printable_preview(const char* data, size_t len, size_t max_bytes = 120) {
    std::ostringstream oss;
    size_t n = len < max_bytes ? len : max_bytes;
    for (size_t i = 0; i < n; ++i) {
        unsigned char c = static_cast<unsigned char>(data[i]);
        if (std::isprint(c) || std::isspace(c)) {
            oss << static_cast<char>(c);
        }
        else {
            oss << '.';
        }
    }
    return oss.str();
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 3 && argc != 4) {
        usage(argv[0]);
        return 1;
    }

    const std::string bind_host = argv[1];
    const std::string bind_port = argv[2];
    const std::string filter = (argc == 4) ? argv[3] : "TL2609";

    try {
        install_signal_handlers();

        int fd = create_udp_bound_socket(bind_host, bind_port);
        std::vector<char> buffer(65535);
        std::uint64_t packet_count = 0;
          std::uint64_t match_count = 0;
          std::uint64_t interval_packets = 0;
          std::uint64_t interval_matches = 0;
          auto stats_last_ts = std::chrono::steady_clock::now();

        std::cout << "receiver bind=" << bind_host << ':' << bind_port
              << " filter=" << filter << std::endl;

        while (running()) {
            sockaddr_storage src_addr;
            socklen_t src_len = sizeof(src_addr);
            ssize_t n = ::recvfrom(fd, buffer.data(), buffer.size(), 0,
                                   reinterpret_cast<sockaddr*>(&src_addr), &src_len);
            if (n < 0) {
                if (errno == EINTR) {
                    continue;
                }
                throw_system_error("recvfrom");
            }

            ++packet_count;
            ++interval_packets;
            const bool match = (n > 0)
                && (std::string(buffer.data(), buffer.data() + n).find(filter) != std::string::npos);
            if (match) {
                ++match_count;
                ++interval_matches;
                std::cout << filter << " pkt#" << packet_count
                          << " from " << sockaddr_to_string(src_addr)
                          << " size=" << n;
                std::cout << " text=" << printable_preview(buffer.data(), static_cast<size_t>(n));
                std::cout << " hex=" << hex_prefix(buffer.data(), static_cast<size_t>(n));
                std::cout << std::endl;
            }

            const auto now = std::chrono::steady_clock::now();
            if (now - stats_last_ts >= std::chrono::seconds(1)) {
                std::cout << "receiver stats total=" << packet_count
                          << " matched=" << match_count
                          << " interval_pkts=" << interval_packets
                          << " interval_matched=" << interval_matches
                          << " last_from=" << sockaddr_to_string(src_addr)
                          << " last_sz=" << n
                          << std::endl;
                stats_last_ts = now;
                interval_packets = 0;
                interval_matches = 0;
            }
        }

        ::close(fd);
        std::cout << "receiver stopped, packets=" << packet_count
                  << " matched=" << match_count << std::endl;
        return 0;
    }
    catch (const std::exception& ex) {
        std::cerr << "receiver error: " << ex.what() << std::endl;
        return 1;
    }
}
