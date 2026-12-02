// tests/support/task_preflight.hpp - preflight checks shared by stages 4-8
// (everything a test needs to create and co_await a my::task<T>).
//
// Include it AFTER "support/harness.hpp" and pass the stage label:
//
//     #define CPPATLAS_TASK_STAGE "stage 5 (continuations)"
//     #include "support/task_preflight.hpp"
//     CPPATLAS_STAGE_GATE(task_preflight::all && ...);
#pragma once

#if !defined(CPPATLAS_TASK_STAGE)
#error "define CPPATLAS_TASK_STAGE before including task_preflight.hpp"
#endif

namespace task_preflight {

template <class P, class R>
concept task_promise_common = requires(P& p) {
    { p.get_return_object() } -> std::same_as<R>;
    p.initial_suspend();
    p.final_suspend();
    p.unhandled_exception();
};

CPPATLAS_PREFLIGHT(has_promise_type,
                   CPPATLAS_TASK_STAGE ": my::task<T> needs a nested `promise_type` with `task get_return_object()`, "
                                       "`initial_suspend()`, `final_suspend() noexcept`, `unhandled_exception()` and "
                                       "`return_value(...)` (`return_void()` for task<void>).",
                   my::task<int>,
                   requires { typename V::promise_type; } &&
                       task_promise_common<typename V::promise_type, V> &&
                       requires(typename V::promise_type& p) { p.return_value(1); });

CPPATLAS_PREFLIGHT(has_void_promise,
                   CPPATLAS_TASK_STAGE ": my::task<void> (also spelled my::task<>) needs a promise_type with "
                                       "`return_void()` instead of `return_value` (a specialization, or a base class "
                                       "shared by both).",
                   my::task<void>,
                   std::same_as<V, my::task<>> && requires { typename V::promise_type; } &&
                       task_promise_common<typename V::promise_type, V> &&
                       requires(typename V::promise_type& p) { p.return_void(); });

CPPATLAS_PREFLIGHT(move_only,
                   CPPATLAS_TASK_STAGE ": my::task<T> must be move-constructible and NOT copyable (it owns its frame).",
                   my::task<int>, std::move_constructible<V> && !std::copy_constructible<V> && std::destructible<V>);

CPPATLAS_PREFLIGHT(awaitable_int,
                   CPPATLAS_TASK_STAGE ": `co_await std::move(t)` on a my::task<int> must produce the int: give task "
                                       "a member `operator co_await() &&` that returns an awaiter (await_ready, "
                                       "await_suspend(std::coroutine_handle<>), await_resume), or those three members "
                                       "directly.",
                   my::task<int>,
                   cppatlas::coro::rvalue_awaitable<V> &&
                       std::convertible_to<cppatlas::coro::await_result_t<V&&>, int>);

CPPATLAS_PREFLIGHT(awaitable_void,
                   CPPATLAS_TASK_STAGE ": `co_await std::move(t)` on a my::task<void> must be valid and produce void.",
                   my::task<void>,
                   cppatlas::coro::rvalue_awaitable<V> && std::is_void_v<cppatlas::coro::await_result_t<V&&>>);

CPPATLAS_PREFLIGHT(awaitable_ref,
                   CPPATLAS_TASK_STAGE ": my::task<T&> must work: `co_return x;` returns a reference to x, and "
                                       "`co_await` produces a T& (a promise specialization that stores a pointer).",
                   my::task<int&>,
                   requires { typename V::promise_type; } &&
                       requires(typename V::promise_type& p, int& x) { p.return_value(x); } &&
                       cppatlas::coro::rvalue_awaitable<V> &&
                       std::same_as<cppatlas::coro::await_result_t<V&&>, int&>);

CPPATLAS_PREFLIGHT(awaitable_move_only,
                   CPPATLAS_TASK_STAGE ": my::task<T> must work for a move-only T without a default constructor: "
                                       "`co_return MoveOnly(1);` and `MoveOnly m = co_await std::move(t);` (store the "
                                       "result in a std::optional<T>, and move it out in await_resume).",
                   my::task<cppatlas::MoveOnly>,
                   requires(typename V::promise_type& p) { p.return_value(cppatlas::MoveOnly(1)); } &&
                       cppatlas::coro::rvalue_awaitable<V> &&
                       std::convertible_to<cppatlas::coro::await_result_t<V&&>, cppatlas::MoveOnly>);

inline constexpr bool all = has_promise_type && has_void_promise && move_only && awaitable_int && awaitable_void &&
                            awaitable_ref && awaitable_move_only;

}  // namespace task_preflight
