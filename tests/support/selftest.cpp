// tests/support/selftest.cpp - the harness checks itself, independently of the
// learner's headers (this target is never linked against include/my).
//
// If one of these fails, the tests cannot be trusted: fix the harness first.
#include <atomic>
#include <coroutine>
#include <exception>
#include <latch>
#include <string>
#include <thread>
#include <utility>

#include "alloc_check.hpp"
#include "coro_fixtures.hpp"
#include "diagnose.hpp"
#include "doctest.h"
#include "tracked.hpp"

using namespace cppatlas;

namespace {

// A minimal awaitable that completes synchronously with a value.
struct ready_value {
    int v;
    bool await_ready() const noexcept { return true; }
    void await_suspend(std::coroutine_handle<>) const noexcept {}
    int await_resume() const noexcept { return v; }
};

// A minimal awaitable through a member operator co_await (rvalue only).
struct via_operator {
    int v;
    ready_value operator co_await() && noexcept { return ready_value{v}; }
};

// A minimal lazy task used only to exercise the fixtures.
struct mini_task {
    struct promise_type {
        int value = 0;
        std::exception_ptr error;
        std::coroutine_handle<> cont = std::noop_coroutine();
        mini_task get_return_object() { return mini_task{std::coroutine_handle<promise_type>::from_promise(*this)}; }
        std::suspend_always initial_suspend() noexcept { return {}; }
        struct fin {
            bool await_ready() noexcept { return false; }
            std::coroutine_handle<> await_suspend(std::coroutine_handle<promise_type> h) noexcept {
                return h.promise().cont;
            }
            void await_resume() noexcept {}
        };
        fin final_suspend() noexcept { return {}; }
        void return_value(int v) { value = v; }
        void unhandled_exception() { error = std::current_exception(); }
    };
    std::coroutine_handle<promise_type> h;
    explicit mini_task(std::coroutine_handle<promise_type> h_) : h(h_) {}
    mini_task(mini_task&& o) noexcept : h(std::exchange(o.h, {})) {}
    ~mini_task() {
        if (h) h.destroy();
    }
    struct awaiter {
        std::coroutine_handle<promise_type> h;
        bool await_ready() noexcept { return false; }
        std::coroutine_handle<> await_suspend(std::coroutine_handle<> c) noexcept {
            h.promise().cont = c;
            return h;
        }
        int await_resume() {
            if (h.promise().error) std::rethrow_exception(h.promise().error);
            return h.promise().value;
        }
    };
    awaiter operator co_await() && noexcept { return awaiter{h}; }
};

mini_task wait_then(test::manual_event& ev, int v) {
    co_await ev;
    co_return v;
}

mini_task hop_then(test::hopper& hop, std::string& where) {
    co_await hop.resume_on_new_thread();
    where = test::thread_tag();
    co_return 7;
}

mini_task throws_after(test::manual_event& ev) {
    co_await ev;
    throw test::Boom(3);
}

mini_task holds_tracked(test::manual_event& ev, Tracked t) {
    co_await ev;
    co_return t.value();
}

}  // namespace

static_assert(coro::rvalue_awaitable<mini_task>);
static_assert(coro::rvalue_awaitable<via_operator>);
static_assert(coro::rvalue_awaitable<ready_value>);
static_assert(!coro::rvalue_awaitable<int>);
static_assert(std::is_same_v<coro::await_result_t<mini_task&&>, int>);
static_assert(std::is_same_v<coro::await_result_t<via_operator&&>, int>);

TEST_CASE("selftest: test::run completes synchronously with a ready awaitable") {
    auto r = test::run(ready_value{5});
    REQUIRE(r.done());
    CHECK(r.finished_count() == 1);
    CHECK(r.result() == 5);
    auto r2 = test::run(via_operator{6});
    REQUIRE(r2.done());
    CHECK(r2.result() == 6);
}

TEST_CASE("selftest: manual_event suspends and resumes a task") {
    test::manual_event ev;
    auto r = test::run(wait_then(ev, 9));
    CHECK_FALSE(r.done());
    CHECK(ev.waiting());
    ev.resume();
    REQUIRE(r.done());
    CHECK(r.result() == 9);
    CHECK_FALSE(ev.waiting());
    CHECK_FALSE(ev.abandoned());
}

TEST_CASE("selftest: manual_event notices that the waiting frame was destroyed") {
    test::manual_event ev;
    reset();
    {
        auto r = test::run(holds_tracked(ev, Tracked(4)));
        CHECK(ev.waiting());
        CHECK(counts().live >= 1);
    }  // destroys the driver, which destroys the task frame suspended on ev
    CHECK_FALSE(ev.waiting());
    CHECK(ev.abandoned());
    CHECK(counts().live == 0);
}

TEST_CASE("selftest: exceptions surface through Run") {
    test::manual_event ev;
    auto r = test::run(throws_after(ev));
    ev.resume();
    REQUIRE(r.done());
    CHECK(r.threw());
    CHECK(r.boom_code() == 3);
    CHECK_THROWS_AS(r.result(), test::Boom);
}

TEST_CASE("selftest: hopper continues on another thread and joins it") {
    std::string where;
    {
        test::hopper hop;
        auto r = test::run(hop_then(hop, where));
        hop.join();
        REQUIRE(r.done());
        CHECK(r.result() == 7);
        CHECK(r.finished_on() != "main");
        CHECK(hop.threads_started() == 0);  // join() clears the list
    }
    CHECK(where != "main");
    CHECK(where.size() >= 2);
}

TEST_CASE("selftest: alloc_check sees allocations freed on another thread") {
    if (!alloc_check::enabled()) return;
    long leaked = -1;
    {
        alloc_check::Scope scope;
        int* p = new int(1);
        std::thread([p] { delete p; }).join();
        int* q = nullptr;
        std::thread([&q] { q = new int(2); }).join();
        delete q;
        scope.stop();
        REQUIRE(scope.reliable());
        leaked = scope.live();
    }
    CHECK(leaked == 0);
}

TEST_CASE("selftest: alloc_check reports a leak from another thread") {
    if (!alloc_check::enabled()) return;
    int* q = nullptr;
    long leaked = -1;
    {
        alloc_check::Scope scope;
        std::thread([&q] { q = new int(3); }).join();
        scope.stop();
        leaked = scope.live();
    }
    delete q;
    CHECK(leaked == 1);
}

TEST_CASE("selftest: AllocWindow counts allocations") {
    if (!alloc_check::enabled()) return;
    alloc_check::AllocWindow w;
    CHECK(w.count() == 0);
    delete new int(1);
    delete new int(2);
    CHECK(w.count() == 2);
    w.restart();
    CHECK(w.count() == 0);
}

TEST_CASE("selftest: counters are consistent across threads") {
    reset();
    {
        std::latch go(4);
        std::thread ts[4];
        for (auto& t : ts)
            t = std::thread([&go] {
                go.arrive_and_wait();
                for (int i = 0; i < 1000; ++i) {
                    Tracked a(i);
                    Tracked b = a;
                    Tracked c = std::move(b);
                    (void)c;
                }
            });
        for (auto& t : ts) t.join();
    }
    const Counts c = counts();
    CHECK(c.live == 0);
    CHECK(c.value_ctor == 4000);
    CHECK(c.copy_ctor == 4000);
    CHECK(c.move_ctor == 4000);
    CHECK(c.dtor == 12000);
    CHECK(c.lifetime_errors() == 0);
}

TEST_CASE("selftest: stack_probe measures frame address spread") {
    test::stack_probe::reset();
    CHECK(test::stack_probe::spread() == 0);
    struct R {
        static void down(int n) {
            test::stack_probe::mark();
            if (n > 0) down(n - 1);
            test::stack_probe::mark();  // not a tail call: the frames really nest
        }
    };
    R::down(50);
    CHECK(test::stack_probe::marks() == 102);
    CHECK(test::stack_probe::spread() > 0);
}

TEST_CASE("selftest: expect::order") {
    test::order_trace tr;
    tr("a");
    tr("b");
    CHECK(expect::order(tr.events(), {"a", "b"}, "x").ok);
    CHECK_FALSE(expect::order(tr.events(), {"b", "a"}, "x").ok);
    CHECK(tr.str() == "a b");
}
