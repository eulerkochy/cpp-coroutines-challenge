// tests/support/alloc_check.hpp - "every allocation made in a test is freed by its end",
// from ANY thread, plus an allocation counter.
//
// WHY. A coroutine frame is heap-allocated by the compiler (operator new) when
// the coroutine is called and freed by handle.destroy() (or by flowing off the
// end of a coroutine that does not suspend finally). A generator or task that
// forgets to destroy its frame leaks it, together with every parameter and
// local inside it. LeakSanitizer can see that, but it does not run on macOS;
// this check works everywhere, sanitizers or not.
//
// HOW. doctest_main.cpp replaces the global operator new / operator delete
// (all of them: plain, array, nothrow, aligned, sized) with malloc-based
// versions. WHILE A TEST BODY RUNS, every pointer they return is recorded in
// a fixed-size table (no allocation inside the hook) and erased again when it
// is deleted - from whichever thread allocates or frees it. A coroutine frame
// allocated on the test thread and destroyed on a worker thread is therefore
// NOT a leak. After the body returns, whatever is still in the table was
// allocated by the test and never freed:
//
//     stage_01.cpp:80: ERROR: 1 allocation(s) (96 bytes) made during this test were never freed ...
//
// Rule for test authors: join every thread the test started before the body
// returns (test::hopper does that in its destructor), so nothing is freed
// after the check.
//
// COUNTER. allocations() counts every call of the replaced operator new since
// the process started (any thread, recording or not). AllocWindow takes a
// snapshot; window.count() is the number of allocations since then:
//
//     cppatlas::alloc_check::AllocWindow w;
//     auto g = numbers();              // creating the generator allocates its frame
//     CHECK(w.count() >= 1);
//
// Never assert an exact frame-allocation count: compilers may elide a frame
// allocation (HALO) when optimizing.
//
// FALSE-POSITIVE GUARDS: only allocations made AND still alive inside the body
// count; the check is reported only for a test that otherwise PASSED; if the
// table overflows the test is not checked; doctest_main.cpp warms up one-time
// lazy allocations before the first test.
//
// ESCAPE HATCH. CPPATLAS_NO_ALLOC_CHECK=1 in the environment disables the
// check at run time; compiling doctest_main.cpp with -DCPPATLAS_NO_ALLOC_CHECK
// does not replace operator new at all. MSVC builds never replace it.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

#if !defined(CPPATLAS_NO_ALLOC_CHECK) && !defined(_MSC_VER)
#define CPPATLAS_ALLOC_CHECK_COMPILED 1
#else
#define CPPATLAS_ALLOC_CHECK_COMPILED 0
#endif

namespace cppatlas::alloc_check {

namespace detail {

inline constexpr std::size_t kSlots = std::size_t{1} << 17;  // power of two
inline constexpr std::size_t kMaxRecorded = kSlots / 2;      // keep probing short
inline void* const kTombstone = reinterpret_cast<void*>(std::uintptr_t{1});

struct Slot {
    void* ptr;
    std::size_t bytes;
};

struct State {
    bool enabled = false;                  // operators replaced AND not disabled by the env
    std::atomic<bool> recording{false};    // a test body is running
    std::atomic<long> total{0};            // every replaced operator new call, ever
    std::atomic<long> failures{0};         // failed doctest asserts in the current test
    std::atomic_flag lock = ATOMIC_FLAG_INIT;
    bool overflow = false;                 // guarded by lock
    std::size_t used = 0;                  // slots ever filled since clear() (live + tombstones)
    long live = 0;                         // recorded allocations not freed yet
    std::size_t live_bytes = 0;
    Slot table[kSlots] = {};
};

inline State& state() noexcept {
    static State s;  // constant-initialized storage: no allocation, no init-order issue
    return s;
}

// A spin lock: a mutex could allocate or recurse into operator new on some platforms.
class Guard {
public:
    explicit Guard(State& s) noexcept : s_(s) {
        while (s_.lock.test_and_set(std::memory_order_acquire)) {
        }
    }
    ~Guard() { s_.lock.clear(std::memory_order_release); }
    Guard(const Guard&) = delete;
    Guard& operator=(const Guard&) = delete;

private:
    State& s_;
};

inline std::size_t hash(void* p) noexcept {
    const auto v = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(p));
    return static_cast<std::size_t>((v >> 4) * 0x9E3779B97F4A7C15ull) & (kSlots - 1);
}

inline void clear() noexcept {
    State& s = state();
    Guard g(s);
    if (s.used != 0)
        for (Slot& slot : s.table) slot = Slot{nullptr, 0};
    s.used = 0;
    s.live = 0;
    s.live_bytes = 0;
    s.overflow = false;
}

// Called by the replaced operator new (doctest_main.cpp). Never allocates.
inline void on_alloc(void* p, std::size_t bytes) noexcept {
    State& s = state();
    s.total.fetch_add(1, std::memory_order_relaxed);
    if (p == nullptr || !s.recording.load(std::memory_order_acquire)) return;
    Guard g(s);
    if (s.used >= kMaxRecorded) {
        s.overflow = true;
        return;
    }
    for (std::size_t i = hash(p);; i = (i + 1) & (kSlots - 1)) {
        Slot& slot = s.table[i];
        if (slot.ptr == nullptr || slot.ptr == kTombstone) {
            if (slot.ptr == nullptr) ++s.used;
            slot = Slot{p, bytes};
            ++s.live;
            s.live_bytes += bytes;
            return;
        }
    }
}

// Called by the replaced operator delete. Never allocates.
inline void on_free(void* p) noexcept {
    State& s = state();
    if (p == nullptr || !s.recording.load(std::memory_order_acquire)) return;
    Guard g(s);
    if (s.live == 0) return;
    for (std::size_t i = hash(p);; i = (i + 1) & (kSlots - 1)) {
        Slot& slot = s.table[i];
        if (slot.ptr == nullptr) return;  // not recorded (allocated before the test)
        if (slot.ptr == p) {
            --s.live;
            s.live_bytes -= slot.bytes;
            slot = Slot{kTombstone, 0};
            return;
        }
    }
}

}  // namespace detail

// RAII: records allocations (of every thread) for the scope's lifetime.
// Scopes do not nest (the inner one would reset the outer one's table).
class Scope {
public:
    Scope() noexcept {
        detail::clear();
        detail::state().recording.store(detail::state().enabled, std::memory_order_release);
    }
    ~Scope() { stop(); }
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;

    // Allocations made in this scope and not freed yet.
    long live() const noexcept {
        detail::Guard g(detail::state());
        return detail::state().live;
    }
    std::size_t live_bytes() const noexcept {
        detail::Guard g(detail::state());
        return detail::state().live_bytes;
    }
    // False when the check is off (not compiled, CPPATLAS_NO_ALLOC_CHECK) or the
    // table overflowed: then live() means nothing.
    bool reliable() const noexcept {
        detail::Guard g(detail::state());
        return detail::state().enabled && !detail::state().overflow;
    }
    void stop() noexcept { detail::state().recording.store(false, std::memory_order_release); }
};

// Is the check active in this process?
inline bool enabled() noexcept { return detail::state().enabled; }

// Every allocation through the replaced operator new since the process started.
// Always 0 when the operators are not replaced (check enabled() first).
inline long allocations() noexcept { return detail::state().total.load(std::memory_order_relaxed); }

// Allocations since construction (or restart()).
class AllocWindow {
public:
    AllocWindow() noexcept : start_(allocations()) {}
    long count() const noexcept { return allocations() - start_; }
    void restart() noexcept { start_ = allocations(); }

private:
    long start_;
};

// Failed doctest assertions in the running test case (maintained by a doctest
// listener in doctest_main.cpp; always 0 if that listener is not linked).
inline long failures_in_current_test() noexcept { return detail::state().failures.load(); }

}  // namespace cppatlas::alloc_check
