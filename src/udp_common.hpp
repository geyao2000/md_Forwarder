#pragma once

#include <arpa/inet.h>
#include <cerrno>
#include <csignal>
#include <cstring>
#include <iostream>
#include <netdb.h>
#include <stdexcept>
#include <string>
#include <sys/socket.h>
#include <unistd.h>

namespace udp_proto {

inline void throw_system_error(const std::string& what) {
    throw std::runtime_error(what + ": " + std::string(std::strerror(errno)));
}

inline int parse_port(const std::string& text) {
    try {
        int port = std::stoi(text);
        if (port <= 0 || port > 65535) {
            throw std::runtime_error("port out of range: " + text);
        }
        return port;
    }
    catch (const std::exception&) {
        throw std::runtime_error("invalid port: " + text);
    }
}

inline sockaddr_storage resolve_address(const std::string& host,
                                        const std::string& port,
                                        bool passive,
                                        socklen_t* out_len) {
    struct addrinfo hints;
    std::memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_DGRAM;
    if (passive) {
        hints.ai_flags = AI_PASSIVE;
    }

    struct addrinfo* result = nullptr;
    const char* node = host.empty() ? nullptr : host.c_str();
    int rc = ::getaddrinfo(node, port.c_str(), &hints, &result);
    if (rc != 0) {
        throw std::runtime_error(std::string("getaddrinfo failed: ") + gai_strerror(rc));
    }

    sockaddr_storage storage;
    std::memset(&storage, 0, sizeof(storage));
    if (!result) {
        ::freeaddrinfo(result);
        throw std::runtime_error("getaddrinfo returned no result");
    }

    std::memcpy(&storage, result->ai_addr, result->ai_addrlen);
    if (out_len) {
        *out_len = static_cast<socklen_t>(result->ai_addrlen);
    }
    ::freeaddrinfo(result);
    return storage;
}

inline int create_udp_bound_socket(const std::string& host, const std::string& port) {
    socklen_t addr_len = 0;
    sockaddr_storage addr = resolve_address(host, port, true, &addr_len);

    int family = addr.ss_family;
    int fd = ::socket(family, SOCK_DGRAM, 0);
    if (fd < 0) {
        throw_system_error("socket");
    }

    int reuse = 1;
    ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
#ifdef SO_REUSEPORT
    ::setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &reuse, sizeof(reuse));
#endif

    if (::bind(fd, reinterpret_cast<sockaddr*>(&addr), addr_len) != 0) {
        int saved = errno;
        ::close(fd);
        errno = saved;
        throw_system_error("bind");
    }

    return fd;
}

inline void join_ipv4_multicast(int fd, const std::string& multicast_ip, const std::string& local_ip) {
    struct ip_mreq mreq;
    std::memset(&mreq, 0, sizeof(mreq));

    if (::inet_pton(AF_INET, multicast_ip.c_str(), &mreq.imr_multiaddr) != 1) {
        throw std::runtime_error("invalid multicast IPv4 address: " + multicast_ip);
    }
    if (::inet_pton(AF_INET, local_ip.c_str(), &mreq.imr_interface) != 1) {
        throw std::runtime_error("invalid local interface IPv4 address: " + local_ip);
    }

    if (::setsockopt(fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &mreq, sizeof(mreq)) != 0) {
        throw_system_error("setsockopt(IP_ADD_MEMBERSHIP)");
    }
}

inline std::string sockaddr_to_string(const sockaddr_storage& addr) {
    char host[INET6_ADDRSTRLEN] = {0};
    char service[32] = {0};

    int rc = ::getnameinfo(reinterpret_cast<const sockaddr*>(&addr),
                           (addr.ss_family == AF_INET) ? sizeof(sockaddr_in) : sizeof(sockaddr_in6),
                           host, sizeof(host), service, sizeof(service),
                           NI_NUMERICHOST | NI_NUMERICSERV);
    if (rc != 0) {
        return std::string("<addr>");
    }
    return std::string(host) + ":" + service;
}

inline volatile std::sig_atomic_t& running_flag() {
    static volatile std::sig_atomic_t flag = 1;
    return flag;
}

inline void signal_handler(int) {
    running_flag() = 0;
}

inline void install_signal_handlers() {
    running_flag() = 1;
    std::signal(SIGINT, signal_handler);
    std::signal(SIGTERM, signal_handler);
}

inline bool running() {
    return running_flag() != 0;
}

} // namespace udp_proto
