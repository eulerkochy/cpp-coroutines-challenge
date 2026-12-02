// my/sync_wait.hpp - YOUR sync_wait (stage 7).
//
//     int main() { return my::sync_wait(answer()) == 42 ? 0 : 1; }
//
// sync_wait(task) is the bridge from ordinary code into coroutines: it starts
// the task on the calling thread and BLOCKS that thread until the task has
// finished - also when the task finished on another thread. It returns the
// task's result (a T, a T&, or nothing for task<void>) or rethrows its
// exception.
//
// The declaration below is a placeholder that keeps the tests compiling;
// replace it with your implementation (stage 7 explains how).
#pragma once

#include <condition_variable>
#include <coroutine>
#include <exception>
#include <mutex>
#include <optional>
#include <type_traits>
#include <utility>

#include "task.hpp"

namespace my {

template <class T>
T sync_wait(task<T> t) = delete;  // TODO(stage 7)

}  // namespace my
