// Stage 4 - lazy-task
// Spec: https://cppatlas.com/build/coroutines/lazy-task
//
// A task<T> is lazy (initial_suspend suspends), move-only, and awaitable:
// `co_await std::move(t)` (or `co_await make()`) starts the task and produces
// its co_return value, moved out of the promise, not copied. task<T&> and
// task<void> work too. In this stage every task finishes without suspending.
//
// The tests drive coroutines with test::run(awaitable) (support/coro_fixtures.hpp):
// a small eager coroutine that co_awaits the awaitable, so `run(t).result()` is
// "what co_await t produced".
#include "support/harness.hpp"

using namespace cppatlas;

#define CPPATLAS_TASK_STAGE "stage 4 (lazy-task)"
#include "support/task_preflight.hpp"

CPPATLAS_STAGE_GATE(task_preflight::all);

namespace {

template <class Task>
Task value_of(int v, test::order_trace* tr) {
    if (tr != nullptr) (*tr)("body " + std::to_string(v));
    co_return v;
}

template <class Task>
Task holds(Tracked t) {
    co_return t.value();
}

template <class Task>
Task make_tracked(int v) {
    co_return Tracked(v);  // a prvalue: moved into the promise
}

template <class Task>
Task plus_one(int x) {
    co_return x + 1;
}

template <class Task>
Task doubled(int x) {
    co_return 2 * co_await plus_one<Task>(x);
}

template <class Task>
Task two_doubled(int x) {
    co_return co_await doubled<Task>(x) + co_await doubled<Task>(x + 1);
}

template <class Task>
Task with_local(test::order_trace* tr) {
    test::on_exit guard(*tr, "locals destroyed");
    Tracked local(1);
    co_return local.value();
}

template <class Task>
Task awaits_with_local(test::order_trace* tr) {
    int v = co_await with_local<Task>(tr);
    (*tr)("outer continues");
    co_return v;
}

template <class Task, class Inner>
Task forward_tracked(int v) {
    Tracked t = co_await make_tracked<Inner>(v);
    co_return std::move(t);
}

}  // namespace

CPPATLAS_TEST("calling a task function does not run its body") {
    test::order_trace tr;
    {
        auto t = value_of<task<int>>(1, &tr);
        VERIFY(expect::order(tr.events(), {}, "before anyone awaited the task",
                             "a task is lazy: initial_suspend() should return std::suspend_always"));
    }
    VERIFY(expect::order(tr.events(), {}, "after the never-awaited task was destroyed",
                         "destroying a task destroys its frame; it does not run the body"));
}

CPPATLAS_TEST("an un-awaited task destroys its frame (and the parameters in it)") {
    {
        auto t = holds<task<int>>(Tracked(3));
        VERIFY(expect::live(1, "the parameter lives in the frame while the task exists"));
    }
    VERIFY(expect::all_destroyed("after the task was destroyed"));
}

CPPATLAS_TEST("co_await on a task runs it and produces its co_return value") {
    test::order_trace tr;
    auto r = test::run(value_of<task<int>>(42, &tr));
    INFO("this task never suspends, so the awaiting coroutine must be done right away");
    REQUIRE(r.done());
    CHECK(r.result() == 42);
    VERIFY(expect::order(tr.events(), {"body 42"}, "the task's body"));
}

CPPATLAS_TEST("task<void>: co_await runs the body") {
    auto body = [](test::order_trace* tr) -> task<void> {
        (*tr)("body");
        co_return;
    };
    test::order_trace tr;
    auto r = test::run(body(&tr));
    REQUIRE(r.done());
    r.result();
    VERIFY(expect::order(tr.events(), {"body"}, "the task<void>'s body"));
}

CPPATLAS_TEST("a task can co_await other tasks") {
    auto add = [](test::order_trace* tr) -> task<int> {
        (*tr)("add starts");
        int a = co_await value_of<task<int>>(20, tr);
        (*tr)("got a");
        int b = co_await value_of<task<int>>(22, tr);
        (*tr)("got b");
        co_return a + b;
    };
    test::order_trace tr;
    auto r = test::run(add(&tr));
    REQUIRE(r.done());
    CHECK(r.result() == 42);
    VERIFY(expect::order(tr.events(), {"add starts", "body 20", "got a", "body 22", "got b"}, "add()",
                         "each co_await must run the inner task to its co_return, then continue the outer one"));
}

CPPATLAS_TEST("three levels of tasks") {
    auto r = test::run(two_doubled<task<int>>(1));
    REQUIRE(r.done());
    CHECK(r.result() == 2 * 2 + 2 * 3);
}

CPPATLAS_TEST("the result is moved out of the task, never copied") {
    CounterScope scope;
    auto r = test::run(make_tracked<task<Tracked>>(7));
    REQUIRE(r.done());
    Tracked t = r.result();
    CHECK(t == 7);
    VERIFY(expect::no_copies(scope.delta(), "co_return Tracked(7) + co_await",
                             "return_value should move (or forward) its argument into the promise, and "
                             "await_resume should return std::move(the stored value)"));
}

CPPATLAS_TEST("the result is moved through two levels of tasks") {
    CounterScope scope;
    auto r = test::run(forward_tracked<task<Tracked>, task<Tracked>>(8));
    REQUIRE(r.done());
    CHECK(r.result() == 8);
    VERIFY(expect::no_copies(scope.delta(), "a Tracked passed up through two tasks"));
}

CPPATLAS_TEST("move-only results, and result types without a default constructor") {
    auto mo = [](int v) -> task<MoveOnly> { co_return MoveOnly(v); };
    auto nd = [](int v) -> task<NoDefault> { co_return NoDefault(v); };
    auto r1 = test::run(mo(1));
    auto r2 = test::run(nd(2));
    REQUIRE(r1.done());
    REQUIRE(r2.done());
    MoveOnly m = r1.result();
    NoDefault n = r2.result();
    CHECK(m == 1);
    INFO("task<T> must not default-construct T (std::optional<T> holds the result without constructing one)");
    CHECK(n == 2);
}

CPPATLAS_TEST("std::string results") {
    auto s = [](int n) -> task<std::string> { co_return std::string(static_cast<std::size_t>(n), 'z'); };
    auto r = test::run(s(50));
    REQUIRE(r.done());
    CHECK(r.result() == std::string(50, 'z'));
}

CPPATLAS_TEST("task<T&> produces a reference to the very object") {
    auto pick = [](int* p) -> task<int&> { co_return *p; };
    int x = 5;
    auto r = test::run(pick(&x));
    REQUIRE(r.done());
    int& ref = r.result();
    INFO("co_await on a task<int&> must produce a reference to x, not a copy");
    CHECK(&ref == &x);
}

CPPATLAS_TEST("a task's locals are destroyed when it finishes") {
    test::order_trace tr;
    auto r = test::run(awaits_with_local<task<int>>(&tr));
    REQUIRE(r.done());
    CHECK(r.result() == 1);
    VERIFY(expect::order(tr.events(), {"locals destroyed", "outer continues"}, "the inner task's locals"));
}
