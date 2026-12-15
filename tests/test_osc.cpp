// Uji pengiriman OSC lewat UDP loopback: terima paket, periksa byte persis.
#include "../src/Osc.h"

#include <cstdio>
#include <sys/time.h>

int main() {
    int rx = ::socket(AF_INET, SOCK_DGRAM, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(47001);
    inet_pton(AF_INET, "127.0.0.1", &a.sin_addr);
    if (bind(rx, (sockaddr*)&a, sizeof a) != 0) { std::perror("bind"); return 2; }
    timeval tv{1, 0};
    setsockopt(rx, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);

    pulse::osc::UdpSender tx;
    if (!tx.open("127.0.0.1", 47001)) { std::puts("open gagal"); return 2; }
    tx.send(pulse::osc::messageFloat("/composition/tempocontroller/tempo", 0.25f));
    tx.send(pulse::osc::messageInt("/composition/tempocontroller/resync", 1));

    char buf[256];
    int ok = 0;
    for (int i = 0; i < 2; ++i) {
        int n = int(recv(rx, buf, sizeof buf, 0));
        if (n <= 0) { std::puts("timeout"); return 1; }
        // semua field OSC harus kelipatan 4 byte
        std::printf("paket %d: %d byte, alamat=%s tag=%s\n", i, n, buf,
                    buf + ((std::strlen(buf) + 4) & ~size_t(3)));
        if (n % 4 != 0) { std::puts("  GAGAL: bukan kelipatan 4"); return 1; }
        if (i == 0) {
            uint32_t u; std::memcpy(&u, buf + n - 4, 4); u = ntohl(u);
            float f; std::memcpy(&f, &u, 4);
            std::printf("  nilai float = %.3f\n", f);
            if (f == 0.25f) ++ok;
        } else {
            uint32_t u; std::memcpy(&u, buf + n - 4, 4); u = ntohl(u);
            std::printf("  nilai int = %u\n", u);
            if (u == 1) ++ok;
        }
    }
    std::puts(ok == 2 ? "OSC lulus" : "OSC GAGAL");
    return ok == 2 ? 0 : 1;
}
