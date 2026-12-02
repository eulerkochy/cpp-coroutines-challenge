// my/when_all.hpp - YOUR when_all (stage 8).
//
//     auto [a, b] = co_await my::when_all(fetch_a(), fetch_b());
//
// when_all(tasks...) returns a task that starts every child task, waits until
// ALL of them have finished (wherever they finish), and produces their results
// as a std::tuple, in argument order. A second overload takes a
// std::vector<task<void>> and produces nothing.
//
// The declarations below are placeholders that keep the tests compiling;
// replace them with your implementation (stage 8 explains how).
#pragma once

#include <atomic>
#include <coroutine>
#include <cstddef>
#include <exception>
#include <mutex>
#include <optional>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include "task.hpp"

namespace my {

template <class... Ts>
task<std::tuple<Ts...>> when_all(task<Ts>... tasks) = delete;  // TODO(stage 8)

task<void> when_all(std::vector<task<void>> tasks) = delete;  // TODO(stage 8)

}  // namespace my
