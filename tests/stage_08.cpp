// Stage 8 - when-all
// Spec: https://cppatlas.com/build/coroutines/when-all
//
// my::when_all(tasks...) returns a task<std::tuple<Ts...>> that starts every
// child before waiting for any of them, resumes the awaiting coroutine exactly
// once - after the LAST child finished, on whichever thread finished it - and
// produces the results in argument order. If a child throws, the others still
// run to completion and the exception is rethrown by the co_await.
// my::when_all(std::vector<task<void>>) does the same for a runtime number of
// task<void>s.
#include "support/harness.hpp"

using namespace cppatlas;

#define CPPATLAS_TASK_STAGE "stage 8 (when-all)"
#include "support/task_preflight.hpp"

namespace preflight {

using IntStringTasks = std::tuple<my::task<int>, my::task<std::string>>;

CPPATLAS_PREFLIGHT(sync_wait_works, "stage 8 (when-all): my::sync_wait(a task<int>) must work (stage 7).",
                   my::task<int>,
                   requires(V t) {
                       { my::sync_wait(std::move(t)) } -> std::same_as<int>;
                   });

CPPATLAS_PREFLIGHT(when_all_tuple,
                   "stage 8 (when-all): needs `template <class... Ts> my::task<std::tuple<Ts...>> "
                   "my::when_all(my::task<Ts>... tasks)`.",
                   IntStringTasks,
                   requires(std::tuple_element_t<0, V> a, std::tuple_element_t<1, V> b) {
                       {
                           my::when_all(std::move(a), std::move(b))
                       } -> std::same_as<my::task<std::tuple<int, std::string>>>;
                   });

CPPATLAS_PREFLIGHT(when_all_vector,
                   "stage 8 (when-all): needs `my::task<void> my::when_all(std::vector<my::task<void>> tasks)`.",
                   std::vector<my::task<void>>,
                   requires(V v) {
                       { my::when_all(std::move(v)) } -> std::same_as<my::task<void>>;
                   });

}  // namespace preflight

CPPATLAS_STAGE_GATE(task_preflight::all && preflight::sync_wait_works && preflight::when_all_tuple &&
                    preflight::when_all_vector);

namespace {

template <class Task>
Task value_of(int v) {
    co_return v;
}

template <class Task>
Task text(int n) {
    co_return std::string(static_cast<std::size_t>(n), 's');
}

template <class Task>
Task tracked(int v) {
    co_return Tracked(v);
}

template <class Task>
Task wait_for(test::manual_event* ev, int v, test::order_trace* tr) {
    (*tr)("start " + std::to_string(v));
    co_await *ev;
    (*tr)("end " + std::to_string(v));
    co_return v;
}

template <class Task>
Task hop_and_return(test::hopper* hop, std::latch* gate, int v) {
    co_await hop->resume_on_new_thread(*gate);
    co_return v;
}

template <class Task>
Task hop_and_count(test::hopper* hop, std::atomic<int>* counter) {
    co_await hop->resume_on_new_thread();
    counter->fetch_add(1);
}

template <class Task>
Task count_now(std::atomic<int>* counter) {
    counter->fetch_add(1);
    co_return;
}

template <class Task>
Task throws_or_counts(int i, int bad, std::atomic<int>* counter) {
    counter->fetch_add(1);
    if (i == bad) throw test::Boom(i);
    co_return;
}

template <class Task>
Task int_throws(int code) {
    if (code != 0) throw test::Boom(code);
    co_return 1;
}

template <class Task>
Task hop_then_throw(test::hopper* hop, int code, std::atomic<int>* counter) {
    co_await hop->resume_on_new_thread();
    counter->fetch_add(1);
    if (code != 0) throw test::Boom(code);
    co_return code;
}

template <class Task, class IntTask, class StringTask>
Task sum_and_size(int a, int b) {
    auto [x, s, y] = co_await my::when_all(value_of<IntTask>(a), text<StringTask>(3), value_of<IntTask>(b));
    co_return x + y + static_cast<int>(s.size());
}

}  // namespace

CPPATLAS_TEST("when_all of tasks that finish at once: results in argument order") {
    auto [a, b, c] = my::sync_wait(my::when_all(value_of<task<int>>(1), value_of<task<int>>(2), value_of<task<int>>(3)));
    CHECK(a == 1);
    CHECK(b == 2);
    CHECK(c == 3);
}

CPPATLAS_TEST("when_all with different result types") {
    auto [n, s] = my::sync_wait(my::when_all(value_of<task<int>>(4), text<task<std::string>>(30)));
    CHECK(n == 4);
    CHECK(s == std::string(30, 's'));
}

CPPATLAS_TEST("co_await my::when_all(...) inside a task") {
    CHECK(my::sync_wait(sum_and_size<task<int>, task<int>, task<std::string>>(10, 20)) == 33);
}

CPPATLAS_TEST("every child starts before the awaiting coroutine waits for any of them") {
    test::manual_event e1, e2, e3;
    test::order_trace tr;
    auto r = test::run(my::when_all(wait_for<task<int>>(&e1, 1, &tr), wait_for<task<int>>(&e2, 2, &tr),
                                    wait_for<task<int>>(&e3, 3, &tr)));
    VERIFY(expect::order(tr.events(), {"start 1", "start 2", "start 3"}, "right after co_await my::when_all(...)",
                         "when_all must START every child (in argument order) before it suspends; awaiting them one "
                         "after the other runs them sequentially, not concurrently"));
    CHECK(e1.waiting());
    CHECK(e2.waiting());
    CHECK(e3.waiting());
    CHECK_FALSE(r.done());
}

CPPATLAS_TEST("the awaiting coroutine resumes once, after the last child, with results in argument order") {
    test::manual_event e1, e2, e3;
    test::order_trace tr;
    auto r = test::run(my::when_all(wait_for<task<int>>(&e1, 1, &tr), wait_for<task<int>>(&e2, 2, &tr),
                                    wait_for<task<int>>(&e3, 3, &tr)));
    REQUIRE(e3.waiting());
    e3.resume();  // children finish in the order 3, 1, 2
    INFO("one of three children finished: the awaiting coroutine must still be suspended");
    REQUIRE_FALSE(r.done());
    REQUIRE(e1.waiting());
    e1.resume();
    INFO("two of three children finished: the awaiting coroutine must still be suspended");
    REQUIRE_FALSE(r.done());
    REQUIRE(e2.waiting());
    e2.resume();
    INFO("the last child finished: it must resume the awaiting coroutine");
    REQUIRE(r.done());
    CHECK(r.finished_count() == 1);
    auto [a, b, c] = r.result();
    INFO("results come back in ARGUMENT order, whatever order the children finished in");
    CHECK(a == 1);
    CHECK(b == 2);
    CHECK(c == 3);
}

CPPATLAS_TEST("results are moved, not copied") {
    CounterScope scope;
    {
        auto [x, y] = my::sync_wait(my::when_all(tracked<task<Tracked>>(1), tracked<task<Tracked>>(2)));
        CHECK(x == 1);
        CHECK(y == 2);
    }
    VERIFY(expect::no_copies(scope.delta(), "when_all of two task<Tracked>",
                             "move each child's result into its slot (std::optional<T>), then move the slots into "
                             "the tuple"));
}

CPPATLAS_TEST("children that finish on different threads at the same moment") {
    // Repeated: the last-child-resumes-the-parent decision is a race between threads.
    for (int round = 0; round < 50; ++round) {
        test::hopper hop;
        std::latch gate(4);
        auto [a, b, c, d] = my::sync_wait(
            my::when_all(hop_and_return<task<int>>(&hop, &gate, 1), hop_and_return<task<int>>(&hop, &gate, 2),
                         hop_and_return<task<int>>(&hop, &gate, 3), hop_and_return<task<int>>(&hop, &gate, 4)));
        REQUIRE(a + b * 10 + c * 100 + d * 1000 == 4321);
    }
}

CPPATLAS_TEST("when_all(std::vector<task<void>>): 64 children on 64 threads") {
    std::atomic<int> counter{0};
    {
        test::hopper hop;
        std::vector<task<void>> children;
        for (int i = 0; i < 64; ++i) children.push_back(hop_and_count<task<void>>(&hop, &counter));
        my::sync_wait(my::when_all(std::move(children)));
        INFO("when_all must not finish before every child has finished");
        CHECK(counter.load() == 64);
    }
}

CPPATLAS_TEST("when_all(std::vector<task<void>>) of tasks that finish at once, and of no tasks at all") {
    std::atomic<int> counter{0};
    std::vector<task<void>> children;
    for (int i = 0; i < 10; ++i) children.push_back(count_now<task<void>>(&counter));
    my::sync_wait(my::when_all(std::move(children)));
    CHECK(counter.load() == 10);
    INFO("an empty vector: nothing to wait for, when_all finishes right away");
    my::sync_wait(my::when_all(std::vector<task<void>>{}));
}

CPPATLAS_TEST("a child's exception is rethrown, after every child has finished") {
    std::atomic<int> counter{0};
    std::vector<task<void>> children;
    for (int i = 0; i < 5; ++i) children.push_back(throws_or_counts<task<void>>(i, 2, &counter));
    bool caught = false;
    try {
        my::sync_wait(my::when_all(std::move(children)));
    } catch (const test::Boom& b) {
        caught = true;
        CHECK(b.code == 2);
    }
    INFO("the exception of child #2 must be rethrown by the co_await on when_all");
    CHECK(caught);
    INFO("the other children must still run to completion (all 5 started)");
    CHECK(counter.load() == 5);
}

CPPATLAS_TEST("an exception in the tuple form, thrown on another thread") {
    test::hopper hop;
    std::atomic<int> counter{0};
    bool caught = false;
    try {
        (void)my::sync_wait(my::when_all(hop_then_throw<task<int>>(&hop, 0, &counter),
                                         hop_then_throw<task<int>>(&hop, 7, &counter),
                                         hop_then_throw<task<int>>(&hop, 0, &counter)));
    } catch (const test::Boom& b) {
        caught = true;
        CHECK(b.code == 7);
    }
    CHECK(caught);
    CHECK(counter.load() == 3);
}

CPPATLAS_TEST("when_all of a single task") {
    auto [x] = my::sync_wait(my::when_all(value_of<task<int>>(9)));
    CHECK(x == 9);
    CHECK_THROWS_AS((void)my::sync_wait(my::when_all(int_throws<task<int>>(3))), test::Boom);
}
