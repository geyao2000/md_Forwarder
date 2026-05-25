#pragma once

#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <fcntl.h>
#include <stdexcept>
#include <string>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace md_forwarder {
namespace shm {

static const std::size_t kRingCapacity = 8192;
static const std::size_t kPayloadMax = 2048;

struct alignas(64) RingSlot {
    std::atomic<std::uint64_t> seq;
    std::uint64_t send_realtime_ns;
    std::uint32_t len;
    std::uint32_t orig_len;
    char payload[kPayloadMax];
};

struct alignas(64) Ring {
    std::uint32_t version;
    std::uint32_t capacity;
    std::uint32_t payload_max;
    std::uint32_t reserved;
    std::atomic<std::uint64_t> write_seq;
    RingSlot slots[kRingCapacity];
};

struct MappedRing {
    int fd;
    Ring* ring;
};

inline std::runtime_error system_error(const std::string& msg) {
    return std::runtime_error(msg + ": " + std::strerror(errno));
}

inline std::size_t ring_map_size() {
    return sizeof(Ring);
}

inline MappedRing map_ring_rw(const std::string& shm_name, bool create) {
    int flags = O_RDWR;
    if (create) {
        flags |= O_CREAT;
    }

    int fd = ::shm_open(shm_name.c_str(), flags, 0666);
    if (fd < 0) {
        throw system_error("shm_open(" + shm_name + ")");
    }

    if (create) {
        if (::ftruncate(fd, static_cast<off_t>(ring_map_size())) != 0) {
            int saved = errno;
            ::close(fd);
            errno = saved;
            throw system_error("ftruncate(" + shm_name + ")");
        }
    }

    void* addr = ::mmap(nullptr, ring_map_size(), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (addr == MAP_FAILED) {
        int saved = errno;
        ::close(fd);
        errno = saved;
        throw system_error("mmap(" + shm_name + ")");
    }

    Ring* ring = reinterpret_cast<Ring*>(addr);
    if (create) {
        ring->version = 1;
        ring->capacity = static_cast<std::uint32_t>(kRingCapacity);
        ring->payload_max = static_cast<std::uint32_t>(kPayloadMax);
        ring->reserved = 0;
        ring->write_seq.store(0, std::memory_order_relaxed);
        for (std::size_t i = 0; i < kRingCapacity; ++i) {
            ring->slots[i].seq.store(0, std::memory_order_relaxed);
            ring->slots[i].send_realtime_ns = 0;
            ring->slots[i].len = 0;
            ring->slots[i].orig_len = 0;
        }
    } else {
        if (ring->version != 1 || ring->capacity != kRingCapacity || ring->payload_max != kPayloadMax) {
            ::munmap(addr, ring_map_size());
            ::close(fd);
            throw std::runtime_error("shm ring layout/version mismatch");
        }
    }

    MappedRing mapped;
    mapped.fd = fd;
    mapped.ring = ring;
    return mapped;
}

inline void unmap_ring(MappedRing* mapped) {
    if (!mapped) {
        return;
    }
    if (mapped->ring) {
        ::munmap(mapped->ring, ring_map_size());
        mapped->ring = nullptr;
    }
    if (mapped->fd >= 0) {
        ::close(mapped->fd);
        mapped->fd = -1;
    }
}

inline bool publish(Ring* ring,
                    const char* payload,
                    std::size_t payload_len,
                    std::uint64_t send_realtime_ns,
                    bool* truncated) {
    if (!ring || !payload) {
        return false;
    }

    const std::uint64_t seq = ring->write_seq.fetch_add(1, std::memory_order_relaxed) + 1;
    RingSlot& slot = ring->slots[seq % kRingCapacity];
    const std::size_t copy_len = (payload_len > kPayloadMax) ? kPayloadMax : payload_len;
    if (truncated) {
        *truncated = payload_len > kPayloadMax;
    }

    slot.send_realtime_ns = send_realtime_ns;
    slot.orig_len = static_cast<std::uint32_t>(payload_len);
    slot.len = static_cast<std::uint32_t>(copy_len);
    std::memcpy(slot.payload, payload, copy_len);
    slot.seq.store(seq, std::memory_order_release);
    return true;
}

} // namespace shm
} // namespace md_forwarder
