#include <cstdint>
#include <cstring>
#include <fcntl.h>
#include <iostream>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/mman.h>
#include <thread>
#include <unistd.h>

int main() {
    std::cout << "[Pillarix Phase 02 Test] start\n";

    // 1. Проверка readlink("/proc/self/exe") и readlinkat
    char exe_buf[256] = {};
    ssize_t elen = readlink("/proc/self/exe", exe_buf, sizeof(exe_buf) - 1);
    if (elen <= 0) {
        std::cerr << "FAIL: readlink(/proc/self/exe) returned " << elen << "\n";
        return 1;
    }
    exe_buf[elen] = '\0';
    std::cout << "readlink(/proc/self/exe) = " << exe_buf << "\n";

    char exe_buf2[256] = {};
    ssize_t elen2 = readlinkat(AT_FDCWD, "/proc/self/exe", exe_buf2, sizeof(exe_buf2) - 1);
    if (elen2 != elen || std::memcmp(exe_buf, exe_buf2, elen) != 0) {
        std::cerr << "FAIL: readlinkat mismatch\n";
        return 2;
    }

    // 2. Проверка eventfd2 + пробуждение poll из другого потока
    int efd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    if (efd < 0) {
        std::cerr << "FAIL: eventfd2 failed\n";
        return 3;
    }

    std::thread waker([efd]() {
        usleep(30000); // 30 мс
        uint64_t val = 7;
        ssize_t w = write(efd, &val, sizeof(val));
        (void)w;
    });

    struct pollfd pfd {};
    pfd.fd = efd;
    pfd.events = POLLIN;
    int pr = poll(&pfd, 1, 2000);
    if (pr != 1 || (pfd.revents & POLLIN) == 0) {
        std::cerr << "FAIL: poll on eventfd returned " << pr << "\n";
        waker.join();
        close(efd);
        return 4;
    }

    uint64_t ev = 0;
    ssize_t rr = read(efd, &ev, sizeof(ev));
    waker.join();
    close(efd);
    if (rr != 8 || ev != 7) {
        std::cerr << "FAIL: eventfd read rr=" << rr << " ev=" << ev << "\n";
        return 5;
    }
    std::cout << "eventfd2 + poll wakeup OK (ev=" << ev << ")\n";

    // 3. Проверка честного munmap (500 x 1 МБ = 500 МБ суммарно в 16 МБ пуле)
    for (int i = 0; i < 500; ++i) {
        void* p = mmap(nullptr, 1024 * 1024, PROT_READ | PROT_WRITE,
                       MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (p == MAP_FAILED) {
            std::cerr << "FAIL: mmap leaked at iter " << i << "\n";
            return 6;
        }
        static_cast<volatile uint8_t*>(p)[0] = 0xAB;
        static_cast<volatile uint8_t*>(p)[1024 * 1024 - 1] = 0xCD;
        if (munmap(p, 1024 * 1024) != 0) {
            std::cerr << "FAIL: munmap failed at iter " << i << "\n";
            return 7;
        }
    }

    // 4. Проверка MAP_FIXED поверх существующего региона
    void* base = mmap(nullptr, 8192, PROT_READ | PROT_WRITE,
                      MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (base == MAP_FAILED) {
        std::cerr << "FAIL: base mmap failed\n";
        return 8;
    }
    void* fixed = mmap(base, 4096, PROT_READ | PROT_WRITE,
                       MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    if (fixed != base) {
        std::cerr << "FAIL: MAP_FIXED mismatch\n";
        munmap(base, 8192);
        return 9;
    }
    munmap(base, 8192);

    std::cout << "mmap/munmap + MAP_FIXED OK (500MB cycled)\n";
    return 0;
}
