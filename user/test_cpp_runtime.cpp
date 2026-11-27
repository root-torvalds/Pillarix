#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

// Проверка TLS (%fs + PT_TLS)
thread_local int tl_counter = 42;
thread_local std::string tl_tag = "init";

// Проверка futex (std::mutex + std::condition_variable)
static std::mutex g_mtx;
static std::condition_variable g_cv;
static int g_ready = 0;
static std::atomic<int> g_sum{0};

static void worker(int id, int iters) {
    tl_counter += id;
    tl_tag = "worker-" + std::to_string(id);

    // Проверка C++ исключений (.eh_frame) внутри потока
    try {
        if (id % 2 == 1) {
            throw std::runtime_error("test exception");
        }
    } catch (const std::runtime_error&) {
        g_sum.fetch_add(1, std::memory_order_relaxed);
    }

    for (int i = 0; i < iters; ++i) {
        g_sum.fetch_add(1, std::memory_order_relaxed);
    }

    {
        std::lock_guard<std::mutex> lk(g_mtx);
        g_ready++;
        if (g_ready == 4) {
            g_cv.notify_one();
        }
    }
}

int main(int argc, char** argv) {
    std::cout << "[Pillarix C++ Runtime Test] argc=" << argc << "\n";
    std::cout << "main thread_local tl_counter=" << tl_counter << " tl_tag=" << tl_tag << "\n";

    std::vector<std::thread> threads;
    for (int i = 0; i < 4; ++i) {
        threads.emplace_back(worker, i, 100);
    }

    {
        std::unique_lock<std::mutex> lk(g_mtx);
        g_cv.wait(lk, [] { return g_ready == 4; });
    }

    for (auto& t : threads) {
        t.join();
    }

    // Главный поток не должен был потерять своё значение tl_counter
    std::cout << "after join: tl_counter=" << tl_counter << " g_sum=" << g_sum.load() << "\n";
    return (tl_counter == 42 && g_sum.load() == 402) ? 0 : 1;
}
