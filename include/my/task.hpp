// my/task.hpp - YOUR task<T> (stages 4-6).
//
// A task<T> is a lazy, move-only coroutine type you co_await:
//
//     my::task<int> answer() { co_return 42; }
//     my::task<int> twice() { co_return 2 * co_await answer(); }
//
//   Stage 4 (lazy-task):          promise_type, co_return, and an awaiter: a task
//            starts when it is awaited and hands its result (moved, not copied)
//            to the awaiting coroutine. task<T>, task<T&>, task<void>.
//   Stage 5 (continuations):      a task that suspends (on an event, a timer,
//            another thread) resumes whoever awaited it when it finishes, and
//            exceptions travel from the task to the co_await.
//   Stage 6 (symmetric-transfer): a loop of a million co_awaits of tasks that
//            finish right away must not overflow the stack.
//
// Nothing is declared yet: the tests of stage 4 will tell you, one message per
// missing piece, what they need. Start from the shape of my::generator: a
// promise_type, a coroutine_handle member, move-only ownership of the frame.
//
// Rules of the challenge:
//   - Keep the class a template with ONE type parameter that defaults to void:
//     my::task<T = void>.
//   - Do not use std::future, std::async or other threads in task<T> itself.
#pragma once

#include <coroutine>
#include <exception>
#include <memory>
#include <optional>
#include <type_traits>
#include <utility>

namespace my {

template <class T = void>
class task {
    // TODO(stage 4)
};

}  // namespace my
