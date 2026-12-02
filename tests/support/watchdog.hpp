// tests/support/watchdog.hpp - name the test case that hangs, instead of a silent timeout.
//
// A deadlock (a lost wakeup in sync_wait, a when_all that never resumes its
// parent, a coroutine that is never resumed while something waits for it)
// would otherwise show up only as "stage N did not finish within 20 s". The
// watchdog is one background thread, started by doctest_main.cpp before the
// first test. CPPATLAS_TEST tells it when a test body starts and ends; if a
// body runs longer than the limit it prints
//
//     stage_07.cpp: ERROR: watchdog: the test case "sync_wait waits for ..." did not finish within 8 s.
//     -> a deadlock or a lost wakeup: ...
//
// and ends the process with exit status 1 (a test failure, not a crash).
//
// CPPATLAS_WATCHDOG_SECONDS=N changes the limit (default 8); 0 turns it off
// (do that when you stop in a debugger).
//
// The watchdog thread never allocates after start-up, so it is invisible to
// the allocation check (alloc_check.hpp).
#pragma once

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

namespace cppatlas::watchdog {

namespace detail {

struct State {
    std::atomic<const char*> test_name{nullptr};
    std::atomic<const char*> test_file{nullptr};
    std::atomic<long long> deadline_ms{0};  // steady_clock ms; 0 = no test running
    long long limit_ms = 0;                 // 0 = off
};

inline State& state() noexcept {
    static State s;
    return s;
}

inline long long now_ms() noexcept {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

}  // namespace detail

// Called once by main(). Reads CPPATLAS_WATCHDOG_SECONDS.
inline void start() {
    detail::State& s = detail::state();
    long seconds = 8;
    if (const char* v = std::getenv("CPPATLAS_WATCHDOG_SECONDS"); v != nullptr && *v != '\0')
        seconds = std::strtol(v, nullptr, 10);
    if (seconds <= 0) return;
    s.limit_ms = seconds * 1000;
    std::thread([&s, seconds] {
        for (;;) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            const long long deadline = s.deadline_ms.load(std::memory_order_acquire);
            if (deadline == 0 || detail::now_ms() < deadline) continue;
            const char* name = s.test_name.load();
            const char* file = s.test_file.load();
            if (file != nullptr && std::strrchr(file, '/') != nullptr) file = std::strrchr(file, '/') + 1;
            std::fflush(stdout);
            std::printf("%s: ERROR: watchdog: the test case \"%s\" did not finish within %ld s.\n"
                        "-> a deadlock or a lost wakeup: something is waiting for a coroutine that is never "
                        "resumed (a continuation that was not stored or not resumed, a when_all counter that "
                        "never reaches zero, a condition_variable notified before anyone waited without a "
                        "predicate to re-check), or an infinite loop.\n"
                        "   (CPPATLAS_WATCHDOG_SECONDS=0 turns this off, e.g. in a debugger.)\n",
                        file ? file : "?", name ? name : "?", seconds);
            std::fflush(stdout);
            std::_Exit(1);
        }
    }).detach();
}

// Called by CPPATLAS_TEST around each test body.
inline void test_begin(const char* name, const char* file) noexcept {
    detail::State& s = detail::state();
    if (s.limit_ms == 0) return;
    s.test_name.store(name);
    s.test_file.store(file);
    s.deadline_ms.store(detail::now_ms() + s.limit_ms, std::memory_order_release);
}

inline void test_end() noexcept { detail::state().deadline_ms.store(0, std::memory_order_release); }

}  // namespace cppatlas::watchdog
