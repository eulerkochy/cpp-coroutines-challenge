// Stage 5 - continuations
// Spec: https://cppatlas.com/build/coroutines/continuations
//
// A task that suspends half-way (here: on a test::manual_event the test resumes
// by hand) must, when it finally finishes, resume the coroutine that awaited it:
// the awaiter stores that coroutine's handle (the continuation) in the promise,
// and final_suspend resumes it. Exceptions thrown by a task are captured by
// unhandled_exception() and rethrown by the co_await that waits for it.
#include "support/harness.hpp"

using namespace cppatlas;

#define CPPATLAS_TASK_STAGE "stage 5 (continuations)"
#include "support/task_preflight.hpp"

CPPATLAS_STAGE_GATE(task_preflight::all);

namespace {

template <class Task>
Task wait_then(test::manual_event* ev, int v, test::order_trace* tr) {
    (*tr)("child waits");
    co_await *ev;
    (*tr)("child resumed");
    co_return v;
}

template <class Task>
Task awaits_child(test::manual_event* ev, test::order_trace* tr) {
    (*tr)("parent starts");
    int v = co_await wait_then<Task>(ev, 7, tr);
    (*tr)("parent got " + std::to_string(v));
    co_return v * 2;
}

template <class Task>
Task level(int depth, test::manual_event* ev) {
    if (depth == 0) {
        co_await *ev;
        co_return 1;
    }
    co_return 1 + co_await level<Task>(depth - 1, ev);
}

template <class Task>
Task throws_now(int code) {
    if (code != 0) throw test::Boom(code);
    co_return 0;
}

template <class Task>
Task throws_after_wait(test::manual_event* ev, int code) {
    co_await *ev;
    throw test::Boom(code);
    co_return 0;  // never reached; makes this a task<int>
}

template <class Task>
Task void_throws_after_wait(test::manual_event* ev, int code) {
    co_await *ev;
    if (code != 0) throw test::Boom(code);
}

template <class IntTask, class Task>
Task catches(int code, test::order_trace* tr) {
    try {
        (void)co_await throws_now<IntTask>(code);
        (*tr)("no exception");
    } catch (const test::Boom& b) {
        (*tr)("caught " + std::to_string(b.code));
    }
    co_return 0;
}

template <class Task>
Task passes_through(test::manual_event* ev, int code) {
    int v = co_await throws_after_wait<Task>(ev, code);  // not caught here
    co_return v + 1;
}

template <class Task>
Task holds_locals(test::manual_event* ev, test::order_trace* tr) {
    test::on_exit guard(*tr, "child locals destroyed");
    Tracked local(1);
    co_await *ev;
    co_return local.value();
}

template <class Task>
Task parent_holds_locals(test::manual_event* ev, test::order_trace* tr) {
    test::on_exit guard(*tr, "parent locals destroyed");
    Tracked local(2);
    int v = co_await holds_locals<Task>(ev, tr);
    co_return v + local.value();
}

template <class Task>
Task waits_twice(test::manual_event* a, test::manual_event* b) {
    co_await *a;
    co_await *b;
    co_return 3;
}

template <class Task>
Task two_children(test::manual_event* a, test::manual_event* b) {
    int x = co_await waits_twice<Task>(a, b);
    int y = co_await waits_twice<Task>(a, b);
    co_return x + y;
}

}  // namespace

CPPATLAS_TEST("a task that suspends resumes its awaiting coroutine when it finishes") {
    test::manual_event ev;
    test::order_trace tr;
    auto r = test::run(awaits_child<task<int>>(&ev, &tr));
    INFO("the child is suspended on the event, so nobody may have finished yet");
    CHECK_FALSE(r.done());
    REQUIRE(ev.waiting());
    VERIFY(expect::order(tr.events(), {"parent starts", "child waits"}, "before the event"));
    ev.resume();
    VERIFY(expect::order(tr.events(), {"parent starts", "child waits", "child resumed", "parent got 7"},
                         "after the event resumed the child",
                         "when the child finishes, its final_suspend must resume the coroutine that awaited it. "
                         "Store that coroutine's handle (the argument of the awaiter's await_suspend) in the "
                         "child's promise, and resume it from the final awaiter."));
    REQUIRE(r.done());
    CHECK(r.result() == 14);
    CHECK(r.finished_count() == 1);
}

CPPATLAS_TEST("a chain of tasks: the innermost suspends, everything resumes in order") {
    test::manual_event ev;
    auto r = test::run(level<task<int>>(5, &ev));
    CHECK_FALSE(r.done());
    REQUIRE(ev.waiting());
    ev.resume();
    REQUIRE(r.done());
    CHECK(r.result() == 6);
}

CPPATLAS_TEST("a task can suspend several times; so can its awaiter") {
    test::manual_event a, b;
    auto r = test::run(two_children<task<int>>(&a, &b));
    for (int i = 0; i < 2; ++i) {
        REQUIRE(a.waiting());
        a.resume();
        CHECK_FALSE(r.done());
        REQUIRE(b.waiting());
        b.resume();
    }
    REQUIRE(r.done());
    CHECK(r.result() == 6);
    CHECK(r.finished_count() == 1);
}

CPPATLAS_TEST("an exception thrown by a task is rethrown by the co_await, where it can be caught") {
    test::order_trace tr;
    auto r = test::run(catches<task<int>, task<int>>(5, &tr));
    REQUIRE(r.done());
    CHECK(r.result() == 0);
    VERIFY(expect::order(tr.events(), {"caught 5"}, "the awaiting coroutine",
                         "unhandled_exception() should store std::current_exception() in the promise; the awaiter's "
                         "await_resume() rethrows it (std::rethrow_exception) in the awaiting coroutine"));
}

CPPATLAS_TEST("no exception, no catch") {
    test::order_trace tr;
    auto r = test::run(catches<task<int>, task<int>>(0, &tr));
    REQUIRE(r.done());
    VERIFY(expect::order(tr.events(), {"no exception"}, "the awaiting coroutine"));
}

CPPATLAS_TEST("an exception thrown after a suspension reaches the awaiter when the task is resumed") {
    test::manual_event ev;
    auto r = test::run(throws_after_wait<task<int>>(&ev, 9));
    CHECK_FALSE(r.done());
    REQUIRE(ev.waiting());
    INFO("ev.resume() resumes the task, which throws: the exception must be captured in the promise, not escape "
         "from resume() (an exception leaving coroutine_handle::resume() ends up in whoever resumed it: here, the "
         "test; in a real program, an event loop or another thread)");
    CHECK_NOTHROW(ev.resume());
    REQUIRE(r.done());
    CHECK(r.boom_code() == 9);
}

CPPATLAS_TEST("an uncaught exception travels through several tasks") {
    test::manual_event ev;
    auto r = test::run(passes_through<task<int>>(&ev, 4));
    REQUIRE(ev.waiting());
    CHECK_NOTHROW(ev.resume());
    REQUIRE(r.done());
    CHECK(r.boom_code() == 4);
}

CPPATLAS_TEST("task<void> propagates exceptions too") {
    test::manual_event ev;
    auto r = test::run(void_throws_after_wait<task<void>>(&ev, 6));
    REQUIRE(ev.waiting());
    CHECK_NOTHROW(ev.resume());
    REQUIRE(r.done());
    CHECK(r.boom_code() == 6);
}

CPPATLAS_TEST("destroying a suspended chain of tasks destroys every frame and every local") {
    test::manual_event ev;
    test::order_trace tr;
    {
        auto r = test::run(parent_holds_locals<task<int>>(&ev, &tr));
        REQUIRE(ev.waiting());
        VERIFY(expect::live(2, "both tasks are suspended; each holds one Tracked local"));
    }  // the driver is destroyed: it owns the parent task, which owns the child task
    CHECK(ev.abandoned());
    VERIFY(expect::order(tr.events(), {"child locals destroyed", "parent locals destroyed"},
                         "after destroying the suspended chain",
                         "a task's destructor destroys its frame; the parent's frame holds the child task (the "
                         "operand of the pending co_await), so destroying the parent destroys the child too"));
    VERIFY(expect::all_destroyed("after destroying the suspended chain"));
}

CPPATLAS_TEST("the awaiting coroutine is resumed exactly once") {
    test::manual_event ev;
    test::order_trace tr;
    auto r = test::run(awaits_child<task<int>>(&ev, &tr));
    ev.resume();
    REQUIRE(r.done());
    CHECK(r.finished_count() == 1);
    CHECK(ev.waits() == 1);
    CHECK(r.result() == 14);
}
