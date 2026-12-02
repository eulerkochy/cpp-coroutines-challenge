// Stage 6 - symmetric-transfer
// Spec: https://cppatlas.com/build/coroutines/symmetric-transfer
//
// When a task finishes without ever suspending, resuming its awaiter with
// `continuation.resume()` from inside final_suspend nests one native stack
// frame per co_await; a loop of co_awaits then overflows the stack. With
// symmetric transfer (await_suspend RETURNS the handle to resume next) the
// compiler jumps to the next coroutine instead of calling it, and a million
// co_awaits run in constant stack space.
//
// The tests measure the native stack with test::stack_probe (the spread of
// frame addresses seen inside the coroutines) before running the big loops, so
// a nesting implementation fails with an explanation instead of a crash.
#include "support/harness.hpp"

using namespace cppatlas;

#define CPPATLAS_TASK_STAGE "stage 6 (symmetric-transfer)"
#include "support/task_preflight.hpp"

CPPATLAS_STAGE_GATE(task_preflight::all);

namespace {

// Generous: a correct implementation measures 0 to a few hundred bytes; a
// nesting one 250+ bytes per co_await, so 2000 co_awaits are well above this.
constexpr std::size_t kMaxSpread = 64 * 1024;

template <class Task>
Task ready(int i) {
    test::stack_probe::mark();
    co_return i;
}

template <class Task, class Inner>
Task loop(int n) {
    long sum = 0;
    for (int i = 0; i < n; ++i) {
        sum += co_await ready<Inner>(i & 7);
        test::stack_probe::mark();
    }
    co_return sum;
}

template <class Task>
Task ready_void() {
    test::stack_probe::mark();
    co_return;
}

template <class Task, class Inner>
Task void_loop(int n) {
    for (int i = 0; i < n; ++i) co_await ready_void<Inner>();
    co_return n;
}

template <class Task>
Task depth(int n) {
    test::stack_probe::mark();
    if (n == 0) co_return 0;
    co_return 1 + co_await depth<Task>(n - 1);
}

long expected_sum(int n) {
    long s = 0;
    for (int i = 0; i < n; ++i) s += i & 7;
    return s;
}

std::string spread_message(std::size_t spread, int n, const char* what) {
    return (Message() << "the native stack grew by " << spread << " bytes during " << n << " " << what
                      << " (allowed: " << kMaxSpread << ").\n"
                      << "-> the awaiting coroutine is resumed by a nested call. When a task finishes, its final "
                         "awaiter must not call continuation.resume() (that runs the rest of the awaiting coroutine "
                         "INSIDE the finished task's frame, one level deeper per co_await): make "
                         "final_awaiter::await_suspend return std::coroutine_handle<> - the continuation - and let "
                         "the compiler jump to it. Likewise the task's awaiter: return the task's handle from "
                         "await_suspend instead of calling h.resume().")
        .str();
}

}  // namespace

CPPATLAS_TEST("a loop of co_awaits on tasks that finish at once runs in constant stack space") {
    constexpr int n = 2000;
    test::stack_probe::reset();
    auto r = test::run(loop<task<long>, task<int>>(n));
    REQUIRE(r.done());
    CHECK(r.result() == expected_sum(n));
    const std::size_t spread = test::stack_probe::spread();
    if (spread > kMaxSpread) FAIL(spread_message(spread, n, "co_awaits in a loop"));
}

CPPATLAS_TEST("a million co_awaits in a loop do not overflow the stack") {
    // Measure first: if the stack grows, a million co_awaits would crash.
    test::stack_probe::reset();
    {
        auto probe = test::run(loop<task<long>, task<int>>(2000));
        REQUIRE(probe.done());
    }
    const std::size_t spread = test::stack_probe::spread();
    if (spread > kMaxSpread) FAIL(spread_message(spread, 2000, "co_awaits in a loop (the million is skipped)"));

    constexpr int n = 1'000'000;
    auto r = test::run(loop<task<long>, task<int>>(n));
    REQUIRE(r.done());
    CHECK(r.result() == expected_sum(n));
}

CPPATLAS_TEST("task<void> too: a loop of co_awaits runs in constant stack space") {
    test::stack_probe::reset();
    {
        auto probe = test::run(void_loop<task<int>, task<void>>(2000));
        REQUIRE(probe.done());
        CHECK(probe.result() == 2000);
    }
    const std::size_t spread = test::stack_probe::spread();
    if (spread > kMaxSpread) FAIL(spread_message(spread, 2000, "co_awaits of task<void> (the long loop is skipped)"));

    auto r = test::run(void_loop<task<int>, task<void>>(300'000));
    REQUIRE(r.done());
    CHECK(r.result() == 300'000);
}

CPPATLAS_TEST("deep recursion: a chain of 100000 nested tasks") {
    test::stack_probe::reset();
    {
        auto probe = test::run(depth<task<int>>(2000));
        REQUIRE(probe.done());
        CHECK(probe.result() == 2000);
    }
    const std::size_t spread = test::stack_probe::spread();
    if (spread > kMaxSpread) FAIL(spread_message(spread, 2000, "nested co_awaits (the deep chain is skipped)"));

    // Every level is a heap frame; the native stack must not care how many.
    auto r = test::run(depth<task<int>>(100'000));
    REQUIRE(r.done());
    CHECK(r.result() == 100'000);
}

CPPATLAS_TEST("symmetric transfer does not change the order of events") {
    // Same observable behaviour as stage 4/5: only the stack usage differs.
    auto r = test::run(loop<task<long>, task<int>>(10));
    REQUIRE(r.done());
    CHECK(r.result() == expected_sum(10));
    CHECK(r.finished_count() == 1);
}
