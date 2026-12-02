// tests/support/coro_fixtures.hpp - drivers, events and probes for testing coroutine types.
//
// Everything here is harness code: it never depends on the learner's headers,
// only on <coroutine>, so the same fixtures test any awaitable type (the
// execution challenge reuses them unchanged).
//
//   test::run(awaitable)         eager driver: co_awaits the awaitable right
//                                away; .done(), .result(), .threw(), .error()
//   test::manual_event ev;       co_await ev suspends until the TEST calls
//                                ev.resume(); detects resuming a destroyed frame
//   test::hopper hop;            co_await hop.resume_on_new_thread() continues
//                                the coroutine on a fresh thread; joined by ~hopper
//   test::stack_probe            frame-address spread, for "constant stack" checks
//   test::order_trace tr;        thread-safe list of event tags: tr("a"); tr.events()
//   test::on_exit x(tr, "~x");   records "~x" in tr when x is destroyed
//   test::Boom                   the exception type test coroutines throw
//   coro::await_result_t<A>      what `co_await std::declval<A>()` produces
//
// RULES for test authors
//   - Coroutine lambdas: captureless only, state passed as parameters. A
//     lambda's captures live in the closure object, not in the coroutine frame,
//     and die with the closure (a classic dangling-reference bug).
//   - Join every thread before the test body returns (hopper's destructor does).
//   - Never assert (CHECK/REQUIRE) on a thread other than the test thread:
//     record what happened (order_trace, atomics) and assert afterwards.
#pragma once

#include <atomic>
#include <coroutine>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <latch>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

#include "doctest.h"

namespace cppatlas {

// ---------------------------------------------------------------------------
// Awaitable introspection
// ---------------------------------------------------------------------------
namespace coro {

template <class A>
concept has_member_co_await = requires(A&& a) { static_cast<A&&>(a).operator co_await(); };

template <class A>
concept is_awaiter = requires(A& a, std::coroutine_handle<> h) {
    { a.await_ready() } -> std::convertible_to<bool>;
    a.await_suspend(h);
    a.await_resume();
};

// The awaiter `co_await a` would use (member operator co_await or a itself).
// Non-member operator co_await is not supported by this harness.
template <class A>
decltype(auto) get_awaiter(A&& a) {
    if constexpr (has_member_co_await<A>)
        return static_cast<A&&>(a).operator co_await();
    else
        return static_cast<A&&>(a);
}

template <class A>
using awaiter_t = decltype(get_awaiter(std::declval<A>()));

template <class A>
using await_result_t = decltype(std::declval<std::remove_reference_t<awaiter_t<A>>&>().await_resume());

// `co_await std::move(a)` is valid for a coroutine whose promise has no await_transform.
template <class A>
concept rvalue_awaitable = (has_member_co_await<A&&> && is_awaiter<std::remove_reference_t<awaiter_t<A&&>>>) ||
                           (!has_member_co_await<A&&> && is_awaiter<std::remove_reference_t<A>>);

}  // namespace coro

namespace test {

// The exception type test coroutines throw on purpose.
struct Boom : std::runtime_error {
    explicit Boom(int code_) : std::runtime_error("test::Boom #" + std::to_string(code_)), code(code_) {}
    int code;
};

// A short, stable name for the current thread: "main" for the test thread,
// "t1", "t2", ... for others (in order of first use).
inline std::string thread_tag() {
    static const std::thread::id main_id = std::this_thread::get_id();
    if (std::this_thread::get_id() == main_id) return "main";
    static std::atomic<int> next{1};
    thread_local int mine = next.fetch_add(1);
    return "t" + std::to_string(mine);
}

// ---------------------------------------------------------------------------
// order_trace: what happened, in which order (thread-safe)
// ---------------------------------------------------------------------------
class order_trace {
public:
    void operator()(std::string tag) {
        std::lock_guard lock(m_);
        events_.push_back(std::move(tag));
    }
    std::vector<std::string> events() const {
        std::lock_guard lock(m_);
        return events_;
    }
    std::string str() const {
        std::lock_guard lock(m_);
        std::string s;
        for (const std::string& e : events_) s += (s.empty() ? "" : " ") + e;
        return s;
    }
    void clear() {
        std::lock_guard lock(m_);
        events_.clear();
    }

private:
    mutable std::mutex m_;
    std::vector<std::string> events_;
};

// RAII marker: records `tag` in the trace when it is destroyed. Put one in a
// coroutine body to see when (and whether) its locals are destroyed.
class on_exit {
public:
    on_exit(order_trace& tr, std::string tag) : tr_(&tr), tag_(std::move(tag)) {}
    ~on_exit() { (*tr_)(tag_); }
    on_exit(const on_exit&) = delete;
    on_exit& operator=(const on_exit&) = delete;

private:
    order_trace* tr_;
    std::string tag_;
};

// ---------------------------------------------------------------------------
// run(awaitable): an eager driver coroutine owned by the returned Run object
// ---------------------------------------------------------------------------
namespace detail {

template <class R>
struct run_storage {
    std::optional<R> value;
    bool has() const noexcept { return value.has_value(); }
    R take() { return std::move(*value); }
};
template <class R>
struct run_storage<R&> {
    R* value = nullptr;
    bool has() const noexcept { return value != nullptr; }
    R& take() { return *value; }
};
template <>
struct run_storage<void> {
    bool done = false;
    bool has() const noexcept { return done; }
    void take() {}
};

template <class R>
struct run_promise;

template <class R>
class run_driver {
public:
    using promise_type = run_promise<R>;
    explicit run_driver(std::coroutine_handle<promise_type> h) noexcept : h_(h) {}
    run_driver(run_driver&& o) noexcept : h_(std::exchange(o.h_, {})) {}
    run_driver& operator=(run_driver&&) = delete;
    ~run_driver() {
        if (h_) h_.destroy();
    }
    std::coroutine_handle<promise_type> handle() const noexcept { return h_; }

private:
    std::coroutine_handle<promise_type> h_;
};

template <class R>
struct run_promise {
    run_storage<R> storage;
    std::exception_ptr error;
    std::atomic<int> finished{0};
    std::string finished_on;

    run_driver<R> get_return_object() noexcept {
        return run_driver<R>{std::coroutine_handle<run_promise>::from_promise(*this)};
    }
    std::suspend_never initial_suspend() const noexcept { return {}; }
    struct final_awaiter {
        bool await_ready() const noexcept { return false; }
        void await_suspend(std::coroutine_handle<run_promise> h) const noexcept {
            h.promise().finished_on = thread_tag();
            h.promise().finished.fetch_add(1, std::memory_order_release);
        }
        void await_resume() const noexcept {}
    };
    final_awaiter final_suspend() const noexcept { return {}; }
    void return_void() const noexcept {}
    void unhandled_exception() noexcept { error = std::current_exception(); }
};

// co_await get_promise<P>{} inside a coroutine with promise P yields P& without suspending.
template <class P>
struct get_promise {
    P* p = nullptr;
    bool await_ready() const noexcept { return false; }
    bool await_suspend(std::coroutine_handle<P> h) noexcept {
        p = &h.promise();
        return false;  // do not actually suspend
    }
    P& await_resume() const noexcept { return *p; }
};

}  // namespace detail

template <class R>
class Run {
public:
    explicit Run(detail::run_driver<R> d) noexcept : d_(std::move(d)) {}
    Run(Run&&) noexcept = default;

    // True once the driver has run to its end (the awaited operation completed,
    // with a value or an exception).
    bool done() const noexcept { return d_.handle().done(); }
    // How many times the driver reached its end (must be 0 or 1).
    int finished_count() const noexcept { return d_.handle().promise().finished.load(std::memory_order_acquire); }
    // thread_tag() of the thread that finished the driver ("main", "t1", ...).
    const std::string& finished_on() const noexcept { return d_.handle().promise().finished_on; }

    bool threw() const noexcept { return done() && d_.handle().promise().error != nullptr; }

    // The exception the awaitable completed with (rethrown), as a test::Boom code,
    // or -1 if it was some other exception, 0 if none.
    int boom_code() const {
        if (!threw()) return 0;
        try {
            std::rethrow_exception(d_.handle().promise().error);
        } catch (const Boom& b) {
            return b.code;
        } catch (...) {
            return -1;
        }
    }

    // The value (moved out; call once). Rethrows the exception, if any.
    // REQUIREs done() first.
    R result() {
        REQUIRE_MESSAGE(done(), "the awaited operation has not finished yet, so there is no result."
                                "\n-> was the awaiting coroutine resumed when the operation completed?");
        auto& p = d_.handle().promise();
        if (p.error) std::rethrow_exception(p.error);
        REQUIRE_MESSAGE(p.storage.has(), "the driver finished without storing a result");
        return p.storage.take();
    }

private:
    detail::run_driver<R> d_;
};

namespace detail {
template <class R, class A>
run_driver<R> run_body(A awaitable) {
    // `awaitable` lives in this frame for as long as the driver does; the
    // Run object destroys the frame (and with it the awaitable).
    auto& p = co_await get_promise<run_promise<R>>{};
    if constexpr (std::is_void_v<R>) {
        co_await std::move(awaitable);
        p.storage.done = true;
    } else if constexpr (std::is_reference_v<R>) {
        p.storage.value = std::addressof(co_await std::move(awaitable));
    } else {
        // Materialize the result once (it is moved into the optional).
        p.storage.value.emplace(co_await std::move(awaitable));
    }
}
}  // namespace detail

// Starts awaiting `a` (moved into the driver frame) and returns at the first
// suspension. For an awaitable that completes synchronously, done() is true
// on return.
template <class A>
auto run(A&& a) {
    using R = coro::await_result_t<std::remove_cvref_t<A>&&>;
    return Run<R>(detail::run_body<R, std::remove_cvref_t<A>>(std::forward<A>(a)));
}

// ---------------------------------------------------------------------------
// manual_event: a coroutine waits on it; the test resumes it explicitly
// ---------------------------------------------------------------------------
class manual_event {
public:
    manual_event() = default;
    manual_event(const manual_event&) = delete;
    manual_event& operator=(const manual_event&) = delete;
    ~manual_event() = default;

    struct awaiter {
        manual_event* ev;
        bool await_ready() const noexcept { return false; }
        void await_suspend(std::coroutine_handle<> h) noexcept {
            ev->h_ = h;
            ev->waiter_ = this;
            ++ev->waits_;
        }
        void await_resume() const noexcept {}
        // Runs when the suspended coroutine's frame is destroyed (the awaiter
        // is a temporary inside the frame): the handle is dead from now on.
        ~awaiter() {
            if (ev != nullptr && ev->waiter_ == this) {
                ev->h_ = {};
                ev->waiter_ = nullptr;
                ev->abandoned_ = true;
            }
        }
    };
    awaiter operator co_await() noexcept { return awaiter{this}; }

    // A coroutine is suspended on this event right now.
    bool waiting() const noexcept { return static_cast<bool>(h_); }
    // A coroutine was destroyed while suspended on this event.
    bool abandoned() const noexcept { return abandoned_; }
    // How many times a coroutine suspended on this event.
    int waits() const noexcept { return waits_; }

    // Resumes the waiting coroutine on the calling thread. If nothing is
    // waiting, records a test failure instead of resuming a dead handle.
    void resume() {
        if (!h_) {
            FAIL_CHECK((abandoned_ ? "test::manual_event::resume(): the coroutine waiting on this event was "
                                     "already destroyed, so it cannot be resumed.\n-> its frame was destroyed "
                                     "while it was suspended (by an owner that should still be waiting for it)."
                                   : "test::manual_event::resume(): no coroutine is waiting on this event (yet)."
                                     "\n-> the coroutine that should co_await this event was never started, or "
                                     "it already finished."));
            return;
        }
        waiter_ = nullptr;
        std::exchange(h_, {}).resume();
    }

private:
    std::coroutine_handle<> h_;
    awaiter* waiter_ = nullptr;
    int waits_ = 0;
    bool abandoned_ = false;
};

// ---------------------------------------------------------------------------
// hopper: continue on a new thread
// ---------------------------------------------------------------------------
class hopper {
public:
    hopper() = default;
    hopper(const hopper&) = delete;
    hopper& operator=(const hopper&) = delete;
    ~hopper() { join(); }

    struct awaiter {
        hopper* hop;
        std::latch* gate;
        bool await_ready() const noexcept { return false; }
        void await_suspend(std::coroutine_handle<> h) {
            hopper* self = hop;  // `this` lives in the frame, which may be gone once the thread runs
            std::latch* g = gate;
            std::lock_guard lock(self->m_);
            self->threads_.emplace_back([h, g] {
                if (g != nullptr) g->arrive_and_wait();
                h.resume();
            });
        }
        void await_resume() const noexcept {}
    };

    // co_await hop.resume_on_new_thread(): the rest of the coroutine runs on a new thread.
    awaiter resume_on_new_thread() noexcept { return awaiter{this, nullptr}; }
    // Same, but the new thread first waits at `gate` (arrive_and_wait), so several
    // coroutines can be released at the same instant.
    awaiter resume_on_new_thread(std::latch& gate) noexcept { return awaiter{this, &gate}; }

    std::size_t threads_started() {
        std::lock_guard lock(m_);
        return threads_.size();
    }

    // Joins every thread started so far (also done by the destructor).
    void join() {
        for (;;) {
            std::thread t;
            {
                std::lock_guard lock(m_);
                for (std::thread& th : threads_)
                    if (th.joinable()) {
                        t = std::move(th);
                        break;
                    }
            }
            if (!t.joinable()) break;
            t.join();
        }
        std::lock_guard lock(m_);
        threads_.clear();
    }

private:
    std::mutex m_;
    std::vector<std::thread> threads_;
};

// ---------------------------------------------------------------------------
// stack_probe: does the native stack grow with the number of co_awaits?
// ---------------------------------------------------------------------------
// Call stack_probe::mark() from inside coroutine bodies; spread() is the
// distance between the highest and the lowest frame address seen since
// reset(). Uses the frame address, not a local's address: Clang's ASan moves
// locals to a separate "fake stack". Test thread only.
namespace stack_probe {
namespace detail {
inline std::uintptr_t lo = UINTPTR_MAX;
inline std::uintptr_t hi = 0;
inline long marks = 0;
}  // namespace detail

inline void reset() noexcept {
    detail::lo = UINTPTR_MAX;
    detail::hi = 0;
    detail::marks = 0;
}

[[gnu::noinline]] inline void mark() noexcept {
    const auto a = reinterpret_cast<std::uintptr_t>(__builtin_frame_address(0));
    if (a < detail::lo) detail::lo = a;
    if (a > detail::hi) detail::hi = a;
    ++detail::marks;
}

inline std::size_t spread() noexcept { return detail::marks == 0 ? 0 : static_cast<std::size_t>(detail::hi - detail::lo); }
inline long marks() noexcept { return detail::marks; }
}  // namespace stack_probe

}  // namespace test
}  // namespace cppatlas
