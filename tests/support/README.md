# Writing stage tests (coroutines harness)

One file per stage: `tests/stage_NN.cpp` -> executable `stage_NN`, ctest test
`stage-NN`, label `stage-NN`. CMake picks up any `tests/stage_01.cpp` ..
`tests/stage_08.cpp` that exists. Use `stage_02.cpp` (generator) and
`stage_05.cpp` (task) as the templates.

This harness is meant to be reused by other coroutine / async challenges: the
fixtures (`coro_fixtures.hpp`), the thread-aware allocation check
(`alloc_check.hpp`), the atomic counters (`tracked.hpp`) and the watchdog
(`watchdog.hpp`) never include the learner's headers. Only `subject.hpp`,
`preflight.hpp` (the `run<my::generator, my::task>` line) and
`task_preflight.hpp` name the learner's types.

## The skeleton (copy it)

```cpp
// Stage 5 - continuations
// Spec: https://cppatlas.com/build/coroutines/continuations
#include "support/harness.hpp"

using namespace cppatlas;

#define CPPATLAS_TASK_STAGE "stage 5 (continuations)"
#include "support/task_preflight.hpp"      // everything needed to create and co_await a task

CPPATLAS_STAGE_GATE(task_preflight::all);

namespace {
template <class Task>                     // helpers that return a task are templates
Task wait_then(test::manual_event* ev, int v) {
    co_await *ev;
    co_return v;
}
}  // namespace

CPPATLAS_TEST("a task that suspends resumes its awaiter") {
    test::manual_event ev;
    auto r = test::run(wait_then<task<int>>(&ev, 7));   // task<int>, NOT my::task<int>
    CHECK_FALSE(r.done());
    ev.resume();
    REQUIRE(r.done());
    CHECK(r.result() == 7);
}
```

## How the gating works

`CPPATLAS_PREFLIGHT(id, "message", Subject, requirement-on-V)` defines a
`constexpr bool` and `static_assert`s it, so a missing member produces exactly
one line per missing piece. `CPPATLAS_TEST(name) { body }` makes `body` a
function template

```cpp
template <template <class...> class generator, template <class...> class task>
static void run();
```

called as `run<my::generator, my::task>()` only when every preflight check
passed (`if constexpr`). Inside the body `generator<int>` and `task<int>` are
dependent types, so coroutine lambdas and helper templates that use them are
not compiled until then. Function templates of the learner (`my::sync_wait`,
`my::when_all`) are called with dependent arguments, which defers them the same
way; the starter declares them as deleted templates so the qualified name
exists.

## Rules

1. Inside `CPPATLAS_TEST` bodies spell the types `generator<T>` / `task<T>`
   (never `my::...`, never `task<>`: write `task<void>`). Helpers are
   templates over the coroutine type: `template <class G> G count_to(int n)`.
2. Coroutine lambdas must be captureless; pass state as parameters (pointers).
   Captures live in the closure object, not in the coroutine frame.
3. Preflight every member the file uses (also those of earlier stages), with a
   message that names the stage, its slug and what to add.
4. A wrong implementation must fail, not crash or hang: `REQUIRE(r.done())`
   before `r.result()`; `REQUIRE(ev.waiting())` before `ev.resume()`
   (`manual_event::resume()` itself refuses to resume a dead or missing
   coroutine); measure stack growth with `stack_probe` before a loop that would
   overflow; rely on the watchdog for hangs.
5. Threads: join every thread before the body returns (`test::hopper` does it
   in its destructor), and assert only on the test thread: record events with
   `order_trace` or atomics, check them afterwards.
6. Generator tests must pass against `std::generator` (`-DUSE_STD=ON`, stages
   1-3): only assert what the standard specifies.
7. Every failure explains itself (`INFO`, `VERIFY(expect::...)`); hints end
   with `-> likely cause / fix`.

## Support API

| header | contents |
|---|---|
| `subject.hpp` | `<my/*.hpp>`, or `my::generator` = `std::generator` under `CPPATLAS_USE_STD`; `cppatlas::testing_std` |
| `preflight.hpp` | `CPPATLAS_PREFLIGHT`, `CPPATLAS_STAGE_GATE`, `CPPATLAS_TEST` (+ automatic end-of-test checks, watchdog arming) |
| `task_preflight.hpp` | the preflight checks for `my::task` shared by stages 4-8 (`task_preflight::all`) |
| `coro_fixtures.hpp` | `test::run`, `test::manual_event`, `test::hopper`, `test::stack_probe`, `test::order_trace`, `test::on_exit`, `test::Boom`, `test::thread_tag()`, `coro::await_result_t`, `coro::rvalue_awaitable` |
| `tracked.hpp` | `Tracked`, `MoveOnly`, `NoDefault`; atomic counters `counts()`, `CounterScope`, `reset()` |
| `diagnose.hpp` | `Verdict`, `Message`, `expect::{all_destroyed, live, lifetime_clean, no_copies, allocations_freed, at_most, order, first_failure}`, `VERIFY` |
| `alloc_check.hpp` | frame-leak check from any thread: `alloc_check::Scope`, `AllocWindow`, `allocations()`, `enabled()` |
| `watchdog.hpp` | names a test case that runs longer than `CPPATLAS_WATCHDOG_SECONDS` (default 8) and exits 1 |
| `trace.hpp` | optional JSON Lines trace of instrumented objects (`CPPATLAS_TRACE=path`) |
| `selftest.cpp` | the fixtures tested on their own (ctest `harness-selftest`) |

### Fixtures

- `auto r = test::run(awaitable);` starts an eager driver coroutine that
  `co_await`s the awaitable (moved into the driver frame) and returns at the
  first suspension. `r.done()`, `r.result()` (moves the value out, rethrows the
  exception), `r.threw()`, `r.boom_code()`, `r.finished_count()` (must be 1:
  a continuation resumed twice shows up here), `r.finished_on()` (thread tag).
  Destroying `r` destroys the driver frame and with it the awaitable.
- `test::manual_event ev; co_await ev;` suspends until the test calls
  `ev.resume()` (on the test thread). `ev.waiting()`, `ev.waits()`,
  `ev.abandoned()` (the waiting frame was destroyed while suspended).
- `test::hopper hop; co_await hop.resume_on_new_thread();` continues the
  coroutine on a new thread; `resume_on_new_thread(latch)` first waits at a
  `std::latch`, to release several coroutines at once. `~hopper` joins.
- `test::stack_probe::{reset, mark, spread, marks}`: call `mark()` inside
  coroutine bodies; `spread()` is the distance between the highest and lowest
  frame address seen (frame addresses, because Clang's ASan moves locals to a
  fake stack). Test thread only.
- `test::order_trace tr; tr("event"); tr.events(); tr.str();` (thread-safe);
  `test::on_exit guard(tr, "tag");` records `tag` when destroyed.

### Automatic checks after every test body

`lifetime_clean()` (no double destroy / use after destroy), `all_destroyed()`
(no instrumented object alive) and, if the test otherwise passed,
`allocations_freed()`: every `operator new` made during the body, on any
thread, was freed by its end. A leaked coroutine frame is reported with its
size. The table is guarded by a spinlock (no allocation in the hook), so
frames created on one thread and destroyed on another are fine. Escape hatch:
`CPPATLAS_NO_ALLOC_CHECK=1`.

### Watchdog

`doctest_main.cpp` starts it; `CPPATLAS_TEST` arms it around each body. A body
that runs longer than the limit prints
`stage_07.cpp: ERROR: watchdog: the test case "..." did not finish within 8 s.`
with a deadlock hint and exits with status 1 (a failure, not a crash).
`CPPATLAS_WATCHDOG_SECONDS=0` turns it off.

### Compiler notes

Symmetric transfer must be a real tail call for stage 6. Clang guarantees it;
GCC needs `-foptimize-sibling-calls` at `-O0` and, under ASan,
`-fno-sanitize-address-use-after-scope` (measured with GCC 16.2). CMakeLists.txt
adds both for GCC. With them, a nesting implementation grows the stack by
about 250-500 bytes per `co_await` while symmetric transfer stays flat, so
stage 6 asserts a spread under 64 KB over 2000 `co_await`s before running a
million.
