#include "shm_ring.hpp"
#include "udp_common.hpp"

#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <iostream>
#include <limits>
#include <numeric>
#include <sched.h>
#include <string>
#include <vector>

using namespace udp_proto;

namespace {

std::uint64_t realtime_now_ns() {
    struct timespec ts;
    ::clock_gettime(CLOCK_REALTIME, &ts);
    return static_cast<std::uint64_t>(ts.tv_sec) * 1000000000ull
         + static_cast<std::uint64_t>(ts.tv_nsec);
}

bool payload_has_filter(const char* data, std::size_t len, const std::string& filter) {
    if (filter.empty()) {
        return true;
    }
    if (len == 0) {
        return false;
    }
    const std::string payload(data, data + len);
    return payload.find(filter) != std::string::npos;
}

std::uint64_t percentile_ns(const std::vector<std::uint64_t>& values, int pct) {
    if (values.empty()) {
        return 0;
    }
    std::vector<std::uint64_t> temp(values);
    std::size_t idx = static_cast<std::size_t>((static_cast<double>(pct) / 100.0) * static_cast<double>(temp.size() - 1));
    std::nth_element(temp.begin(), temp.begin() + idx, temp.end());
    return temp[idx];
}

void usage(const char* argv0) {
    std::cerr
        << "Usage: " << argv0 << " [shm_name] [filter]\n"
        << "Example: " << argv0 << " /mdfwd_ring0 TL2609\n"
        << "Example: " << argv0 << " /mdfwd_ring0\n";
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 1 && argc != 2 && argc != 3) {
        usage(argv[0]);
        return 1;
    }

    const std::string shm_name = (argc >= 2) ? argv[1] : "/mdfwd_ring0";
    const std::string filter = (argc == 3) ? argv[2] : "";

    md_forwarder::shm::MappedRing mapped;
    mapped.fd = -1;
    mapped.ring = nullptr;

    try {
        install_signal_handlers();
        mapped = md_forwarder::shm::map_ring_rw(shm_name, false);

        std::uint64_t next_seq = 0;
        std::uint64_t total = 0;
        std::uint64_t matched = 0;
        std::uint64_t lost = 0;
        std::uint64_t truncated = 0;
        std::uint64_t lat_sum = 0;
        std::uint64_t lat_min = std::numeric_limits<std::uint64_t>::max();
        std::uint64_t lat_max = 0;
        std::vector<std::uint64_t> latency_samples;
        latency_samples.reserve(100000);
        auto last_stats = std::chrono::steady_clock::now();
        std::uint32_t idle_loops = 0;

        std::cout << "shm_subscriber name=" << shm_name;
        if (!filter.empty()) {
            std::cout << " filter=" << filter;
        }
        std::cout << std::endl;

        while (running()) {
            const std::uint64_t write_seq = mapped.ring->write_seq.load(std::memory_order_acquire);
            if (write_seq == 0) {
                continue;
            }

            if (next_seq == 0) {
                next_seq = write_seq + 1;
            }

            if (write_seq + 1 < next_seq) {
                next_seq = write_seq + 1;
            }

            const std::uint64_t floor_seq = (write_seq > mapped.ring->capacity)
                ? (write_seq - mapped.ring->capacity + 1)
                : 1;
            if (next_seq < floor_seq) {
                lost += (floor_seq - next_seq);
                next_seq = floor_seq;
            }

            bool consumed = false;
            while (next_seq <= write_seq) {
                md_forwarder::shm::RingSlot& slot = mapped.ring->slots[next_seq % mapped.ring->capacity];
                const std::uint64_t slot_seq = slot.seq.load(std::memory_order_acquire);
                if (slot_seq != next_seq) {
                    break;
                }

                ++total;
                if (slot.orig_len > slot.len) {
                    ++truncated;
                }

                if (payload_has_filter(slot.payload, slot.len, filter)) {
                    ++matched;
                    const std::uint64_t now_ns = realtime_now_ns();
                    if (now_ns >= slot.send_realtime_ns) {
                        const std::uint64_t d = now_ns - slot.send_realtime_ns;
                        lat_sum += d;
                        if (d < lat_min) {
                            lat_min = d;
                        }
                        if (d > lat_max) {
                            lat_max = d;
                        }
                        latency_samples.push_back(d);
                    }
                }

                ++next_seq;
                consumed = true;
            }

            if (consumed) {
                idle_loops = 0;
            }

            const auto now = std::chrono::steady_clock::now();
            if (now - last_stats >= std::chrono::seconds(1)) {
                std::uint64_t avg = latency_samples.empty() ? 0 : (lat_sum / latency_samples.size());
                std::uint64_t p50 = percentile_ns(latency_samples, 50);
                std::uint64_t p95 = percentile_ns(latency_samples, 95);
                std::uint64_t p99 = percentile_ns(latency_samples, 99);
                std::cout << "shm stats total=" << total
                          << " matched=" << matched
                          << " lost=" << lost
                          << " trunc=" << truncated
                          << " e2e_ns(avg/min/p50/p95/p99/max)="
                          << avg << '/'
                          << (latency_samples.empty() ? 0 : lat_min) << '/'
                          << p50 << '/'
                          << p95 << '/'
                          << p99 << '/'
                          << lat_max
                          << std::endl;
                last_stats = now;
            }

            if (!consumed) {
                ++idle_loops;
                if (idle_loops >= 1000) {
                    ::sched_yield();
                    idle_loops = 0;
                }
            }
        }

        std::uint64_t avg = latency_samples.empty() ? 0 : (lat_sum / latency_samples.size());
        std::uint64_t p50 = percentile_ns(latency_samples, 50);
        std::uint64_t p95 = percentile_ns(latency_samples, 95);
        std::uint64_t p99 = percentile_ns(latency_samples, 99);
        std::cout << "shm_subscriber stopped total=" << total
                  << " matched=" << matched
                  << " lost=" << lost
                  << " trunc=" << truncated
                  << " e2e_ns(avg/min/p50/p95/p99/max)="
                  << avg << '/'
                  << (latency_samples.empty() ? 0 : lat_min) << '/'
                  << p50 << '/'
                  << p95 << '/'
                  << p99 << '/'
                  << lat_max
                  << std::endl;

        md_forwarder::shm::unmap_ring(&mapped);
        return 0;
    }
    catch (const std::exception& ex) {
        if (mapped.ring || mapped.fd >= 0) {
            md_forwarder::shm::unmap_ring(&mapped);
        }
        std::cerr << "shm_subscriber error: " << ex.what() << std::endl;
        return 1;
    }
}
