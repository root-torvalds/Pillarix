#include <iostream>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

int main() {
    // 1. Тест Demand Paging: 4 МБ в куче (1024 страницы), обращение к разным страницам
    size_t sz = 4 * 1024 * 1024;
    auto* buf = static_cast<volatile int*>(mmap(nullptr, sz, PROT_READ | PROT_WRITE,
                                                 MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    if (buf == MAP_FAILED) { std::cout << "FAIL: mmap\n"; return 1; }
    buf[0] = 111;
    buf[500 * 1024] = 222;
    buf[1023 * 1024] = 333;
    if (buf[0] != 111 || buf[500 * 1024] != 222 || buf[1023 * 1024] != 333) {
        std::cout << "FAIL: demand paging mismatch\n";
        return 2;
    }
    std::cout << "PASS: Demand Paging (4 MB)\n";

    // 2. Тест fork() и изоляции памяти между CR3
    volatile int shared_var = 42;
    pid_t pid = fork();
    if (pid < 0) { std::cout << "FAIL: fork returned " << pid << "\n"; return 3; }

    if (pid == 0) {
        shared_var = 999; // не должно повлиять на родителя
        std::cout << "CHILD: pid=" << getpid() << " var=" << shared_var << "\n";
        _exit(77);
    } else {
        int st = 0;
        waitpid(pid, &st, 0);
        int code = (st >> 8) & 0xFF;
        std::cout << "PARENT: child=" << pid << " exit=" << code << " var=" << shared_var << "\n";
        if (code == 77 && shared_var == 42) {
            std::cout << "PASS: fork() + CR3 isolation\n";
            return 0;
        }
        std::cout << "FAIL: isolation or exit code\n";
        return 4;
    }
}