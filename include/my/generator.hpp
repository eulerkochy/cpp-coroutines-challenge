// my/generator.hpp - YOUR generator<T> (stages 1-3).
//
// This challenge has four files to edit, one per part:
//   include/my/generator.hpp   stages 1-3   a lazy generator<T> (this file)
//   include/my/task.hpp        stages 4-6   a lazy task<T> you can co_await
//   include/my/sync_wait.hpp   stage 7      block a thread until a task finishes
//   include/my/when_all.hpp    stage 8      run several tasks, wait for all of them
//
// Get graded with `./cppatlas submit`. It sends these files to the cppatlas
// grader (no local compiler needed), prints a [tester::#N] log for the stage
// you are on, and advances you when it passes. Each stage's spec lives at
// https://cppatlas.com/build/coroutines/<stage-slug>.
// Optional: `./cppatlas test` builds and runs the same tests locally (needs
// GCC 14+ or Clang 19+, CMake and Ninja).
//
// STAGE 1 (free pass, proves the submit loop works):
//   1) Uncomment the 2 lines marked with "STAGE 1" below (the move constructor
//      and the destructor: whoever owns the coroutine_handle destroys the frame).
//   2) Run `./cppatlas submit`.
//   3) It passes and advances you to stage 2.
//
// Everything else below COMPILES but is deliberately wrong, so the tests fail
// cleanly until you implement it.
//
//   Stage 1 (coroutine-frame):    calling a generator function allocates a
//            frame and runs nothing; the generator object owns the frame.
//   Stage 2 (yield-and-iterate):  co_yield, begin()/end(), an input iterator,
//            range-for.
//   Stage 3 (generator-lifetime): move assignment, swap, exceptions thrown by
//            the body, abandoning a generator half-way.
//
// Rules of the challenge:
//   - Do not include <generator> or wrap std::generator.
//   - Keep the class a template with ONE type parameter: my::generator<T>,
//     where T is a non-reference type and `*it` is a T&& (like std::generator<T>).
#pragma once

#include <coroutine>  // std::coroutine_handle, std::suspend_always, std::suspend_never
#include <cstddef>    // std::ptrdiff_t
#include <exception>  // std::exception_ptr, std::current_exception, std::rethrow_exception
#include <iterator>   // std::default_sentinel_t
#include <memory>     // std::addressof
#include <stdexcept>  // std::logic_error (used by the stubs below)
#include <type_traits>
#include <utility>    // std::exchange, std::move

namespace my {

template <class T>
class generator {
public:
    using value_type = std::remove_cv_t<T>;
    using reference = T&&;  // what *it returns

    // The compiler looks up generator<T>::promise_type to find out how a
    // coroutine returning generator<T> behaves.
    class promise_type {
    public:
        // ------------------------------------------------------------ stage 1
        // Called first, when the frame has been allocated: build the object the
        // caller gets back. It owns the frame through a coroutine_handle.
        generator get_return_object() noexcept { return generator{handle::from_promise(*this)}; }

        // Lazy: suspend before the first line of the body. Nothing runs until
        // somebody asks for the first value.
        std::suspend_always initial_suspend() const noexcept { return {}; }

        // Suspend at the end too: then the frame stays alive after the body
        // finished, and the generator (which still holds the handle) frees it.
        std::suspend_always final_suspend() const noexcept { return {}; }

        void return_void() const noexcept {}

        // ------------------------------------------------------------ stage 3
        void unhandled_exception() noexcept {
            // TODO(stage 3): the body threw. Remember the exception
            // (std::current_exception()) and rethrow it to whoever resumed the
            // body (begin() / operator++). Right now it is silently swallowed.
        }

        // ------------------------------------------------------------ stage 2
        // `co_yield expr` calls yield_value(expr) and co_awaits the result.
        std::suspend_always yield_value(T&& value) noexcept {
            // TODO(stage 2): remember where the value is (it lives in the frame
            // until the body is resumed), then suspend.
            (void)value;
            return {};
        }

        std::suspend_always yield_value(const T& value) {
            // TODO(stage 2): an lvalue (a local variable of the body) may be
            // changed by the body after it resumes, and *it hands out a T&& the
            // consumer may move from. std::generator therefore yields a COPY
            // of an lvalue, kept alive until the body resumes. Hint: return an
            // awaiter that holds the copy, instead of std::suspend_always.
            (void)value;
            return {};
        }
    };

    using handle = std::coroutine_handle<promise_type>;

    // ---------------------------------------------------------------- stage 2
    class iterator {
    public:
        using value_type = generator::value_type;
        using difference_type = std::ptrdiff_t;

        reference operator*() const {
            throw std::logic_error("my::generator::iterator::operator* is not implemented yet (stage 2)");
        }

        iterator& operator++() {
            // TODO(stage 2): resume the body, up to its next co_yield (or its end).
            throw std::logic_error("my::generator::iterator::operator++ is not implemented yet (stage 2)");
        }
        void operator++(int) { ++*this; }

        friend bool operator==(const iterator& it, std::default_sentinel_t) noexcept {
            // TODO(stage 2): the iteration is over when the body has finished.
            (void)it;
            return true;
        }

    private:
        friend generator;
        explicit iterator(handle h) noexcept : h_(h) {}
        handle h_;
    };

    iterator begin() {
        // TODO(stage 2): run the body up to its first co_yield (or its end),
        // then return an iterator that refers to the frame.
        throw std::logic_error("my::generator::begin() is not implemented yet (stage 2)");
    }

    std::default_sentinel_t end() const noexcept { return {}; }

    // ---------------------------------------------------------------- stage 1
    generator(generator&& other) noexcept {
        // h_ = std::exchange(other.h_, {});  // STAGE 1: uncomment this line
        (void)other;  // placeholder: the moved-from generator must not own the frame any more
    }

    ~generator() {
        // if (h_) h_.destroy();  // STAGE 1: uncomment this line
    }

    // ---------------------------------------------------------------- stage 3
    // Move assignment is stage 3. Until then it is disabled, so the
    // compiler-generated version cannot silently leak the frame we owned.
    generator& operator=(generator&&) = delete;

private:
    explicit generator(handle h) noexcept : h_(h) {}
    handle h_;
};

}  // namespace my
