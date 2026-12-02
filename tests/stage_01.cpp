// Stage 1 - coroutine-frame
// Spec: https://cppatlas.com/build/coroutines/coroutine-frame
//
// Calling a coroutine allocates its frame and runs nothing (initial_suspend
// suspends); the generator object owns the frame through a coroutine_handle
// and destroys it exactly once.
//
// ---------------------------------------------------------------------------
// THE STAGE FILE PATTERN (every stage copies it; details in tests/support/README.md)
//
//   #include "support/harness.hpp"
//   using namespace cppatlas;
//
//   namespace preflight {            // 1. one check per member the tests use
//   CPPATLAS_PREFLIGHT(has_begin,
//       "stage 2 (yield-and-iterate): my::generator<T> needs `iterator begin()`.",
//       my::generator<int>,
//       requires(V& g) { g.begin(); });
//   }
//   CPPATLAS_STAGE_GATE(preflight::has_begin && ...);     // 2. AND them all
//
//   CPPATLAS_TEST("values come out in order") {            // 3. gated test bodies
//       auto count = [](int n) -> generator<int> {          // `generator` and `task`
//           for (int i = 0; i < n; ++i) co_yield i;         // are my::generator and
//       };                                                  // my::task, but DEPENDENT:
//       for (int x : count(3)) ...                          // never compiled when a
//   }                                                       // preflight check failed
//
// Missing member => the learner sees ONLY the static_assert message(s).
// Coroutine lambdas: captureless, state passed as parameters (captures live in
// the closure, not in the frame).
// ---------------------------------------------------------------------------
#include "support/harness.hpp"

using namespace cppatlas;

namespace preflight {

template <class G>
concept generator_coroutine_type = requires { typename G::promise_type; } && requires(typename G::promise_type& p) {
    { p.get_return_object() } -> std::same_as<G>;
    p.initial_suspend();
    p.final_suspend();
    p.return_void();
    p.unhandled_exception();
};

CPPATLAS_PREFLIGHT(has_promise_type,
                   "stage 1 (coroutine-frame): my::generator<T> needs a nested `promise_type` with "
                   "`generator get_return_object()`, `initial_suspend()`, `final_suspend() noexcept`, "
                   "`return_void()` and `unhandled_exception()`.",
                   my::generator<int>, generator_coroutine_type<V>);

CPPATLAS_PREFLIGHT(move_only,
                   "stage 1 (coroutine-frame): my::generator<T> must be move-constructible and NOT "
                   "copy-constructible (two copies would destroy the same frame twice).",
                   my::generator<int>, std::move_constructible<V> && !std::copy_constructible<V> && std::destructible<V>);

}  // namespace preflight

CPPATLAS_STAGE_GATE(preflight::has_promise_type && preflight::move_only);

namespace {
// Parameters of a coroutine are copied/moved INTO its frame; a Tracked
// parameter is therefore alive exactly as long as the frame is.
template <class G>
G holds(Tracked, test::order_trace* tr) {
    if (tr != nullptr) (*tr)("body runs");
    co_return;
}
}  // namespace

CPPATLAS_TEST("calling a generator function does not run its body") {
    test::order_trace tr;
    {
        auto g = holds<generator<int>>(Tracked(1), &tr);
        INFO("initial_suspend() must suspend: a generator is lazy, nothing runs before the first value is asked for");
        VERIFY(expect::order(tr.events(), {}, "right after the call",
                             "initial_suspend() should return std::suspend_always"));
    }
    VERIFY(expect::order(tr.events(), {}, "after destroying the (never iterated) generator",
                         "destroying a suspended coroutine destroys its frame, it does not run the body"));
}

CPPATLAS_TEST("the frame, with the parameters in it, lives as long as the generator") {
    {
        auto g = holds<generator<int>>(Tracked(7), nullptr);
        INFO("the Tracked argument was moved into the coroutine frame and must stay alive while the generator exists");
        VERIFY(expect::live(1, "parameters live in the frame until it is destroyed"));
    }
    VERIFY(expect::all_destroyed("after the generator was destroyed"));
}

CPPATLAS_TEST("calling a generator function allocates a frame, destroying the generator frees it") {
    // The freeing part is checked automatically at the end of every test: an
    // allocation made during a test and still alive at its end is a leaked frame.
    alloc_check::AllocWindow window;
    {
        auto g = holds<generator<int>>(Tracked(3), nullptr);
        if (alloc_check::enabled()) {
            INFO("the compiler allocates the coroutine frame with operator new when the function is called");
            CHECK(window.count() >= 1);
        }
    }
}

CPPATLAS_TEST("a moved-from generator no longer owns the frame") {
    {
        auto a = holds<generator<int>>(Tracked(5), nullptr);
        {
            auto b = std::move(a);
            VERIFY(expect::live(1, "moving the generator must not copy or destroy the frame"));
            {
                auto c = std::move(b);  // b is moved-from now
            }  // c destroyed: the frame goes with it
            VERIFY(expect::live(0, "the generator that owned the frame was destroyed, so the frame (and the "
                                   "parameter in it) must be gone. If it is still alive, the frame stayed with the "
                                   "moved-from generator (or was never destroyed)."));
        }  // b destroyed: owns nothing, must not touch the frame again
        VERIFY(expect::lifetime_clean());
    }  // a destroyed: owns nothing either
    VERIFY(expect::lifetime_clean());
}

CPPATLAS_TEST("each call creates its own frame") {
    {
        auto a = holds<generator<int>>(Tracked(1), nullptr);
        auto b = holds<generator<int>>(Tracked(2), nullptr);
        auto c = holds<generator<int>>(Tracked(3), nullptr);
        VERIFY(expect::live(3, "three calls, three frames, three parameters"));
    }
    VERIFY(expect::all_destroyed("after the three generators were destroyed"));
}
