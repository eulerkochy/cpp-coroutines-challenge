// tests/support/diagnose.hpp - checks that EXPLAIN what went wrong.
//
// A failing check should tell the learner what their coroutine type probably
// does wrong, not just "3 != 0". The pattern:
//
//     cppatlas::CounterScope scope;
//     int x = test::run(make_value()).result();
//     VERIFY(expect::no_copies(scope.delta(), "co_await on a task<Tracked>", "-> move the result out"));
//
// VERIFY(verdict) records a doctest check at the CALLER's file:line and prints
// the verdict's message on failure. REQUIRE_VERIFY(verdict) aborts the test
// case on failure. Verdict factories live in cppatlas::expect; every message
// ends with a "-> " line that suggests the likely cause.
#pragma once

#include <cstddef>
#include <initializer_list>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "doctest.h"
#include "tracked.hpp"

namespace cppatlas {

struct Verdict {
    bool ok = true;
    std::string message;

    static Verdict pass() { return {true, {}}; }
    static Verdict fail(std::string msg) { return {false, std::move(msg)}; }
    explicit operator bool() const noexcept { return ok; }
};

// Tiny string builder: Message() << "a" << 1 << "b"  converts to std::string.
class Message {
public:
    template <class T>
    Message& operator<<(const T& v) {
        os_ << v;
        return *this;
    }
    std::string str() const { return os_.str(); }
    operator std::string() const { return str(); }  // NOLINT(google-explicit-constructor)

private:
    std::ostringstream os_;
};

namespace expect {

// No instrumented objects may be alive "now".
inline Verdict all_destroyed(std::string_view when) {
    const long live = counts().live;
    if (live == 0) return Verdict::pass();
    detail::ledger().reported_live = true;
    Message m;
    if (live > 0) {
        m << live << " Tracked/MoveOnly/NoDefault object(s) still alive " << when << "."
          << "\n-> a coroutine frame was never destroyed (its parameters and locals live in the frame), or a "
             "stored result was never destroyed. Whoever owns the coroutine_handle must call destroy() "
             "exactly once.";
    } else {
        m << "more objects were destroyed than constructed (live = " << live << ") " << when << "."
          << "\n-> something was destroyed twice: is a coroutine frame destroyed by two owners (a moved-from "
             "generator/task that still holds the handle)?";
    }
    return Verdict::fail(m);
}

// Exactly `expected` instrumented objects alive right now.
inline Verdict live(long expected, std::string_view hint = {}) {
    const long got = counts().live;
    if (got == expected) return Verdict::pass();
    Message m;
    m << "expected " << expected << " live Tracked object(s), found " << got << ".";
    if (!hint.empty()) m << "\n-> " << hint;
    return Verdict::fail(m);
}

// No double-destroy / use-after-destroy so far.
inline Verdict lifetime_clean() {
    const Counts c = counts();
    if (c.lifetime_errors() == 0) return Verdict::pass();
    detail::ledger().reported_lifetime = true;
    Message m;
    m << "object lifetime error(s) detected: ";
    if (c.bad_destroy) m << c.bad_destroy << " bad destroy ";
    if (c.use_after_destroy) m << c.use_after_destroy << " use after destroy ";
    m << "\nfirst one: " << first_lifetime_error();
    if (c.bad_destroy)
        m << "\n-> a coroutine frame was destroyed twice: after a move, the moved-from object must not own "
             "the handle any more (std::exchange(other.h_, {})).";
    else
        m << "\n-> a value was read after the object holding it died: is the frame destroyed before the "
             "result is moved out, or is a yielded value read after the generator resumed?";
    return Verdict::fail(m);
}

inline Verdict no_copies(const Counts& d, std::string_view what, std::string_view hint = {}) {
    if (d.copies() == 0) return Verdict::pass();
    Message m;
    m << what << " must not copy, but it performed: " << to_string(d);
    if (!hint.empty()) m << "\n-> " << hint;
    return Verdict::fail(m);
}

// `n` allocations (`bytes` bytes) made during a test were never freed.
inline Verdict allocations_freed(long n, std::size_t bytes) {
    if (n <= 0) return Verdict::pass();
    return Verdict::fail(Message()
                         << n << " allocation(s) (" << bytes << " bytes) made during this test were never freed."
                         << "\n-> a coroutine frame leaked. The compiler allocates a frame when a coroutine is "
                            "called; it is freed only by handle.destroy(), or by running off the end when "
                            "final_suspend() does not suspend. A generator/task must destroy() its handle in "
                            "its destructor (and in move assignment, before taking the other's handle).");
}

// The first failing verdict of the list, or pass.
inline Verdict first_failure(std::initializer_list<Verdict> verdicts) {
    for (const Verdict& v : verdicts)
        if (!v.ok) return v;
    return Verdict::pass();
}

inline Verdict at_most(long got, long bound, std::string_view what, std::string_view hint = {}) {
    if (got <= bound) return Verdict::pass();
    Message m;
    m << what << ": expected at most " << bound << ", saw " << got << ".";
    if (!hint.empty()) m << "\n-> " << hint;
    return Verdict::fail(m);
}

// Exactly `expected` events of the trace, in that order.
inline Verdict order(const std::vector<std::string>& got, std::initializer_list<std::string_view> expected,
                     std::string_view what, std::string_view hint = {}) {
    bool same = got.size() == expected.size();
    if (same) {
        std::size_t i = 0;
        for (std::string_view e : expected)
            if (got[i++] != e) same = false;
    }
    if (same) return Verdict::pass();
    Message m;
    m << what << ": expected the events\n    ";
    for (std::string_view e : expected) m << e << ' ';
    m << "\n  but saw\n    ";
    for (const std::string& g : got) m << g << ' ';
    if (got.empty()) m << "(nothing)";
    if (!hint.empty()) m << "\n-> " << hint;
    return Verdict::fail(m);
}

}  // namespace expect

}  // namespace cppatlas

#define CPPATLAS_VERIFY(...)                                                \
    do {                                                                    \
        const ::cppatlas::Verdict cppatlas_verdict_ = (__VA_ARGS__);        \
        if (cppatlas_verdict_.ok) {                                         \
            CHECK(true);                                                    \
        } else {                                                            \
            FAIL_CHECK(cppatlas_verdict_.message);                          \
        }                                                                   \
    } while (false)

#define CPPATLAS_REQUIRE_VERIFY(...)                                        \
    do {                                                                    \
        const ::cppatlas::Verdict cppatlas_verdict_ = (__VA_ARGS__);        \
        if (cppatlas_verdict_.ok) {                                         \
            CHECK(true);                                                    \
        } else {                                                            \
            FAIL(cppatlas_verdict_.message);                                \
        }                                                                   \
    } while (false)

#if !defined(CPPATLAS_NO_SHORT_MACROS)
#define VERIFY(...) CPPATLAS_VERIFY(__VA_ARGS__)
#define REQUIRE_VERIFY(...) CPPATLAS_REQUIRE_VERIFY(__VA_ARGS__)
#endif
