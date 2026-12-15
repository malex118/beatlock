// Osc.h - encoder OSC minimal + pengirim UDP (Winsock di Windows, POSIX di tempat lain).
#pragma once

#include <cstdint>
#include <cstring>
#include <string>

#ifdef _WIN32
  #include <winsock2.h>
  #include <ws2tcpip.h>
#else
  #include <arpa/inet.h>
  #include <netinet/in.h>
  #include <sys/socket.h>
  #include <unistd.h>
#endif

namespace pulse {
namespace osc {

inline void padTo4(std::string& s) {
    while (s.size() % 4) s.push_back('\0');
}
inline void putString(std::string& s, const std::string& v) {
    s += v;
    s.push_back('\0');
    padTo4(s);
}
inline void putInt32(std::string& s, int32_t v) {
    uint32_t u = htonl(uint32_t(v));
    s.append(reinterpret_cast<const char*>(&u), 4);
}
inline void putFloat32(std::string& s, float f) {
    uint32_t u;
    std::memcpy(&u, &f, 4);
    u = htonl(u);
    s.append(reinterpret_cast<const char*>(&u), 4);
}

inline std::string messageFloat(const std::string& address, float v) {
    std::string m;
    putString(m, address);
    putString(m, ",f");
    putFloat32(m, v);
    return m;
}
inline std::string messageInt(const std::string& address, int32_t v) {
    std::string m;
    putString(m, address);
    putString(m, ",i");
    putInt32(m, v);
    return m;
}

class UdpSender {
public:
    UdpSender() = default;
    ~UdpSender() { close(); }
    UdpSender(const UdpSender&) = delete;
    UdpSender& operator=(const UdpSender&) = delete;

    bool open(const char* host, int port) {
        close();
#ifdef _WIN32
        WSADATA wsa;
        if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return false;
        wsa_ = true;
#endif
        sock_ = int(::socket(AF_INET, SOCK_DGRAM, 0));
        if (sock_ < 0) return false;
        std::memset(&addr_, 0, sizeof(addr_));
        addr_.sin_family = AF_INET;
        addr_.sin_port = htons(uint16_t(port));
        if (inet_pton(AF_INET, host, &addr_.sin_addr) != 1) { close(); return false; }
        return true;
    }
    void close() {
        if (sock_ >= 0) {
#ifdef _WIN32
            ::closesocket(SOCKET(sock_));
#else
            ::close(sock_);
#endif
            sock_ = -1;
        }
#ifdef _WIN32
        if (wsa_) { WSACleanup(); wsa_ = false; }
#endif
    }
    bool send(const std::string& packet) {
        if (sock_ < 0) return false;
        int r = int(::sendto(sock_, packet.data(), int(packet.size()), 0,
                             reinterpret_cast<const sockaddr*>(&addr_), sizeof(addr_)));
        return r == int(packet.size());
    }

private:
    int sock_ = -1;
    sockaddr_in addr_{};
#ifdef _WIN32
    bool wsa_ = false;
#endif
};

}  // namespace osc
}  // namespace pulse
