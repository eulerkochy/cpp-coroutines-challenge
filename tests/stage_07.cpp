// Stage 7 - sync-wait
// Spec: https://cppatlas.com/build/coroutines/sync-wait
//
// my::sync_wait(task) starts the task on the calling thread and blocks until
// it has finished - also when the task moved itself to another thread
// (test::hopper) and finished there. It returns the task's result (T, T&, or
// void), or rethrows its exception, and destroys the task's frame before it
// returns.
//
// A hang (a lost wakeup) is reported by the watchdog, naming the test case.
#include "support/harness.hpp"

using namespace cppatlas;

#define CPPATLAS_TASK_STAGE "stage 7 (sync-wait)"
#include "support/task_preflight.hpp"

namespace preflight {

CPPATLAS_PREFLIGHT(sync_wait_value,
                   "stage 7 (sync-wait): needs `template <class T> T my::sync_wait(my::task<T> t)`: "
                   "my::sync_wait(a task<int>) must return the int.",
                   my::task<int>,
                   requires(V t) {
                       { my::sync_wait(std::move(t)) } -> std::same_as<int>;
                   });

CPPATLAS_PREFLIGHT(sync_wait_void, "stage 7 (sync-wait): my::sync_wait(a task<void>) must work (and return void).",
                   my::task<void>,
                   requires(V t) {
                       { my::sync_wait(std::move(t)) } -> std::same_as<void>;
                   });

CPPATLAS_PREFLIGHT(sync_wait_ref, "stage 7 (sync-wait): my::sync_wait(a task<int&>) must return an int&.",
                   my::task<int&>,
                   requires(V t) {
                       { my::sync_wait(std::move(t)) } -> std::same_as<int&>;
                   });

CPPATLAS_PREFLIGHT(sync_wait_move_only,
                   "stage 7 (sync-wait): my::sync_wait(a task<MoveOnly>) must return the MoveOnly (moved out).",
                   my::task<cppatlas::MoveOnly>,
                   requires(V t) {
                       { my::sync_wait(std::move(t)) } -> std::same_as<cppatlas::MoveOnly>;
                   });

}  // namespace preflight

CPPATLAS_STAGE_GATE(task_preflight::all && preflight::sync_wait_value && preflight::sync_wait_void &&
                    preflight::sync_wait_ref && preflight::sync_wait_move_only);

namespace {

template <class Task>
Task answer() {
    co_return 42;
}

template <class Task>
Task hop_then(test::hopper* hop, int v, std::string* finished_on) {
    co_await hop->resume_on_new_thread();
    *finished_on = test::thread_tag();
    co_return v;
}

template <class Task>
Task hop_twice(test::hopper* hop, int v) {
    co_await hop->resume_on_new_thread();
    co_await hop->resume_on_new_thread();
    co_return v;
}

template <class Task, class Inner>
Task awaits_hopping_child(test::hopper* hop, int v) {
    std::string where;
    int x = co_await hop_then<Inner>(hop, v, &where);
    co_return x + 1;
}

template <class Task>
Task hop_then_throw(test::hopper* hop, int code) {
    co_await hop->resume_on_new_thread();
    throw test::Boom(code);
    co_return 0;
}

template <class Task>
Task throw_now(int code) {
    throw test::Boom(code);
    co_return 0;
}

template <class Task>
Task void_hop(test::hopper* hop, std::atomic<int>* counter) {
    co_await hop->resume_on_new_thread();
    counter->fetch_add(1);
}

template <class Task>
Task pick(int* p) {
    co_return *p;
}

template <class Task>
Task hop_tracked(test::hopper* hop, int v) {
    Tracked local(v);
    co_await hop->resume_on_new_thread();
    co_return std::move(local);
}

template <class Task>
Task hop_move_only(test::hopper* hop, int v) {
    co_await hop->resume_on_new_thread();
    co_return MoveOnly(v);
}

template <class Task>
Task hop_with_locals(test::hopper* hop, test::order_trace* tr) {
    test::on_exit guard(*tr, "locals destroyed");
    Tracked local(3);
    co_await hop->resume_on_new_thread();
    co_return local.value();
}

}  // namespace

CPPATLAS_TEST("sync_wait returns the result of a task that finishes right away") {
    CHECK(my::sync_wait(answer<task<int>>()) == 42);
}

CPPATLAS_TEST("sync_wait(task<void>) runs the task to its end") {
    std::atomic<int> counter{0};
    {
        test::hopper hop;
        my::sync_wait(void_hop<task<void>>(&hop, &counter));
        INFO("sync_wait must not return before the task has finished");
        CHECK(counter.load() == 1);
    }
}

CPPATLAS_TEST("sync_wait waits for a task that finishes on another thread") {
    test::hopper hop;
    std::string finished_on;
    const int v = my::sync_wait(hop_then<task<int>>(&hop, 7, &finished_on));
    CHECK(v == 7);
    INFO("the task moved itself to a new thread and finished there");
    CHECK(finished_on != "main");
}

CPPATLAS_TEST("a task that hops twice, and a parent task awaiting a hopping child") {
    test::hopper hop;
    CHECK(my::sync_wait(hop_twice<task<int>>(&hop, 5)) == 5);
    CHECK(my::sync_wait(awaits_hopping_child<task<int>, task<int>>(&hop, 8)) == 9);
}

CPPATLAS_TEST("sync_wait rethrows the task's exception") {
    test::hopper hop;
    CHECK_THROWS_AS(my::sync_wait(throw_now<task<int>>(1)), test::Boom);
    bool caught = false;
    try {
        (void)my::sync_wait(hop_then_throw<task<int>>(&hop, 2));
    } catch (const test::Boom& b) {
        caught = true;
        CHECK(b.code == 2);
    }
    INFO("an exception thrown on the other thread must be rethrown by sync_wait on the calling thread");
    CHECK(caught);
}

CPPATLAS_TEST("sync_wait(task<T&>) returns a reference to the very object") {
    int x = 1;
    int& ref = my::sync_wait(pick<task<int&>>(&x));
    CHECK(&ref == &x);
}

CPPATLAS_TEST("results are moved, not copied, also across threads") {
    test::hopper hop;
    CounterScope scope;
    Tracked t = my::sync_wait(hop_tracked<task<Tracked>>(&hop, 4));
    CHECK(t == 4);
    MoveOnly m = my::sync_wait(hop_move_only<task<MoveOnly>>(&hop, 5));
    CHECK(m == 5);
    VERIFY(expect::no_copies(scope.delta(), "sync_wait of a task<Tracked>",
                             "store the result in a std::optional<T> (not a T: no default constructor needed) and "
                             "return std::move(*result)"));
}

CPPATLAS_TEST("the task's frame is destroyed before sync_wait returns") {
    test::hopper hop;
    test::order_trace tr;
    const int v = my::sync_wait(hop_with_locals<task<int>>(&hop, &tr));
    CHECK(v == 3);
    VERIFY(expect::order(tr.events(), {"locals destroyed"}, "when sync_wait returned"));
    VERIFY(expect::live(0, "sync_wait owns the task; it must destroy the task (and its frame) before returning"));
}

CPPATLAS_TEST("200 sync_waits in a row, each on a task that finishes on another thread") {
    // A wakeup lost to a race (the other thread finishes before the waiting
    // thread starts to wait, and the waiter does not check a flag first)
    // shows up as a hang here; the watchdog names this test.
    test::hopper hop;
    long sum = 0;
    std::string where;
    for (int i = 0; i < 200; ++i) {
        sum += my::sync_wait(hop_then<task<int>>(&hop, i, &where));
        if (i % 50 == 49) hop.join();
    }
    CHECK(sum == 199 * 200 / 2);
}

CPPATLAS_TEST("sync_wait from several threads at once") {
    std::atomic<long> sum{0};
    {
        std::vector<std::thread> threads;
        for (int t = 0; t < 4; ++t)
            threads.emplace_back([&sum, t] {
                test::hopper hop;  // one per thread
                std::string where;
                for (int i = 0; i < 25; ++i) sum.fetch_add(my::sync_wait(hop_then<task<int>>(&hop, t * 100 + i, &where)));
            });
        for (auto& th : threads) th.join();
    }
    long expected = 0;
    for (int t = 0; t < 4; ++t)
        for (int i = 0; i < 25; ++i) expected += t * 100 + i;
    CHECK(sum.load() == expected);
}
