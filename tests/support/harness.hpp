// tests/support/harness.hpp - the only header a stage TU includes.
//
//   #include "support/harness.hpp"
//
// Pulls in: doctest (declarations only; main() lives in doctest_main.cpp, built
// once), subject.hpp (my::generator, my::task, my::sync_wait, my::when_all),
// tracked.hpp (instrumented value types and counters), diagnose.hpp (VERIFY +
// cppatlas::expect), coro_fixtures.hpp (test::run, manual_event, hopper,
// stack_probe, order_trace), preflight.hpp (CPPATLAS_PREFLIGHT /
// CPPATLAS_STAGE_GATE / CPPATLAS_TEST), trace.hpp (optional JSON trace),
// alloc_check.hpp (leaked-frame check), watchdog.hpp (names a hanging test).
// See README.md in this directory.
#pragma once

#include <concepts>
#include <coroutine>
#include <cstddef>
#include <iterator>
#include <ranges>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include "alloc_check.hpp"
#include "doctest.h"
#include "subject.hpp"
#include "trace.hpp"
#include "tracked.hpp"
#include "diagnose.hpp"
#include "coro_fixtures.hpp"
#include "watchdog.hpp"
#include "preflight.hpp"
