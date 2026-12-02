// tests/support/subject.hpp - the ONE place that decides what the tests are testing.
//
//   default              the learner's headers: <my/generator.hpp>, <my/task.hpp>,
//                        <my/sync_wait.hpp>, <my/when_all.hpp>
//   -DUSE_STD=ON         CMake defines CPPATLAS_USE_STD: my::generator<T> becomes
//                        an alias for C++23's std::generator<T>. Only stages 1-3
//                        (the generator stages) are built in that mode: the
//                        standard library has no task, sync_wait or when_all
//                        (std::execution::task is C++26 and not shipped by GCC 16
//                        or LLVM 21).
//
// USE_STD exists to keep the generator tests honest: they must pass against
// std::generator, so they only assert what the standard guarantees.
#pragma once

#if defined(CPPATLAS_USE_STD)

#include <version>
#if !defined(__cpp_lib_generator)
#error "USE_STD=ON needs std::generator (C++23 <generator>: libstdc++ 14 or newer). This standard library does not provide it (libc++ 21 does not)."
#endif
#include <generator>

namespace my {
template <class T>
using generator = std::generator<T>;
template <class T = void>
class task;  // not tested under USE_STD
}  // namespace my

namespace cppatlas {
inline constexpr bool testing_std = true;
}

#else

#include <my/generator.hpp>
#include <my/task.hpp>
#include <my/sync_wait.hpp>
#include <my/when_all.hpp>

namespace cppatlas {
inline constexpr bool testing_std = false;
}

#endif
