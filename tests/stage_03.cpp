// Stage 3 - generator-lifetime
// Spec: https://cppatlas.com/build/coroutines/generator-lifetime
//
// Abandoning a generator half-way destroys the suspended body's locals (and
// frees the frame). An exception thrown by the body reaches the consumer from
// begin() / operator++. Move assignment destroys the frame it replaces; swap
// exchanges frames.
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
                   "stage 3 (generator-lifetime): my::generator<T> needs a nested `promise_type` (stage 1).",
                   my::generator<int>, generator_coroutine_type<V>);

CPPATLAS_PREFLIGHT(input_range,
                   "stage 3 (generator-lifetime): my::generator<T> must be a std::ranges::input_range with "
                   "`T&&` as its reference type (stage 2).",
                   my::generator<Tracked>,
                   std::ranges::input_range<V> && std::same_as<std::ranges::range_reference_t<V>, Tracked&&> &&
                       requires(typename V::promise_type& p, Tracked t) { p.yield_value(std::move(t)); });

CPPATLAS_PREFLIGHT(move_assignable,
                   "stage 3 (generator-lifetime): my::generator<T> needs a move assignment operator "
                   "`generator& operator=(generator&& other) noexcept`: destroy the frame you own (if any), "
                   "then take other's.",
                   my::generator<int>, std::is_move_assignable_v<V> && !std::is_copy_assignable_v<V>);

CPPATLAS_PREFLIGHT(swappable,
                   "stage 3 (generator-lifetime): my::generator<T> must be swappable (std::ranges::swap): "
                   "move construction + move assignment are enough, or add a `swap`.",
                   my::generator<int>, std::swappable<V>);

}  // namespace preflight

CPPATLAS_STAGE_GATE(preflight::has_promise_type && preflight::input_range && preflight::move_assignable &&
                    preflight::swappable);

namespace {

template <class G>
G with_locals(test::order_trace* tr, int n) {
    test::on_exit guard(*tr, "locals destroyed");
    Tracked local(100);
    for (int i = 1; i <= n; ++i) co_yield Tracked(i);
    (*tr)("body finished");
}

template <class G>
G count_from(int first, int n) {
    for (int i = first; i < first + n; ++i) co_yield i;
}

template <class G>
G throws_after(int good, test::order_trace* tr) {
    test::on_exit guard(*tr, "locals destroyed");
    for (int i = 1; i <= good; ++i) co_yield i;
    throw test::Boom(good);
}

}  // namespace

CPPATLAS_TEST("abandoning a generator half-way destroys the locals of the suspended body") {
    test::order_trace tr;
    {
        auto g = with_locals<generator<Tracked>>(&tr, 5);
        auto it = g.begin();
        REQUIRE(it != g.end());
        CHECK(*it == 1);
        ++it;
        CHECK(*it == 2);
        VERIFY(expect::live(2, "the body is suspended at its 2nd co_yield: its local Tracked(100) and the yielded "
                               "Tracked(2) are alive (Tracked(1) died when the body resumed)"));
    }  // the generator dies with the body suspended at a co_yield
    VERIFY(expect::order(tr.events(), {"locals destroyed"}, "after the generator was destroyed half-way",
                         "the generator's destructor must call handle.destroy(): that runs the destructors of "
                         "every local that is alive at the suspension point, and frees the frame. The body itself "
                         "must NOT run to its end."));
    VERIFY(expect::all_destroyed("after the generator was destroyed half-way"));
}

CPPATLAS_TEST("a generator that ran to its end destroys its locals before the consumer sees end()") {
    test::order_trace tr;
    {
        auto g = with_locals<generator<Tracked>>(&tr, 2);
        int n = 0;
        for (auto it = g.begin(); it != g.end(); ++it) ++n;
        CHECK(n == 2);
        VERIFY(expect::order(tr.events(), {"body finished", "locals destroyed"}, "when the iteration ended",
                             "after the last co_yield the body runs to its end; its locals die there, the frame "
                             "itself stays (final_suspend suspends) until the generator is destroyed"));
    }
}

CPPATLAS_TEST("an exception thrown before the first co_yield comes out of begin()") {
    test::order_trace tr;
    auto g = throws_after<generator<int>>(0, &tr);
    bool caught = false;
    try {
        (void)g.begin();
    } catch (const test::Boom& b) {
        caught = true;
        CHECK(b.code == 0);
    }
    INFO("unhandled_exception() must not swallow the exception: store std::current_exception() and rethrow it from "
         "begin() (or rethrow it right there with `throw;`)");
    CHECK(caught);
    VERIFY(expect::order(tr.events(), {"locals destroyed"}, "after the exception",
                         "the body's locals are destroyed while the exception leaves the body"));
}

CPPATLAS_TEST("an exception thrown after some values comes out of operator++, and the iteration ends") {
    test::order_trace tr;
    auto g = throws_after<generator<int>>(2, &tr);
    std::vector<int> got;
    bool caught = false;
    auto it = g.begin();
    try {
        for (; it != g.end(); ++it) got.push_back(*it);
    } catch (const test::Boom& b) {
        caught = true;
        CHECK(b.code == 2);
    }
    CHECK(got == std::vector<int>{1, 2});
    INFO("the exception thrown by the body must reach the consumer from the operator++ that resumed it");
    REQUIRE(caught);
    INFO("after the exception, the body is finished: the iterator must equal end()");
    CHECK(it == g.end());
}

CPPATLAS_TEST("move assignment destroys the frame it replaces and takes over the other one") {
    test::order_trace tr;
    {
        auto g = with_locals<generator<Tracked>>(&tr, 5);
        auto it = g.begin();
        CHECK(*it == 1);
        g = with_locals<generator<Tracked>>(&tr, 2);  // the first body is suspended at a co_yield
        VERIFY(expect::order(tr.events(), {"locals destroyed"}, "right after the move assignment",
                             "operator= must destroy the frame it owned before taking the other one; otherwise "
                             "that frame (and every local in it) leaks"));
        std::vector<int> got;
        for (auto&& t : g) got.push_back(t.value());
        CHECK(got == std::vector<int>{1, 2});
    }
    VERIFY(expect::all_destroyed("after the generator was destroyed"));
}

CPPATLAS_TEST("move-assigning into a moved-from generator") {
    auto a = count_from<generator<int>>(1, 3);
    auto b = std::move(a);
    a = count_from<generator<int>>(10, 2);  // a owns nothing right now
    std::vector<int> got;
    for (int x : a) got.push_back(x);
    for (int x : b) got.push_back(x);
    CHECK(got == std::vector<int>{10, 11, 1, 2, 3});
}

CPPATLAS_TEST("swap exchanges the frames") {
    auto a = count_from<generator<int>>(1, 2);
    auto b = count_from<generator<int>>(7, 3);
    std::ranges::swap(a, b);
    std::vector<int> ga, gb;
    for (int x : a) ga.push_back(x);
    for (int x : b) gb.push_back(x);
    CHECK(ga == std::vector<int>{7, 8, 9});
    CHECK(gb == std::vector<int>{1, 2});
}

CPPATLAS_TEST("generators in a std::vector (moved around by reallocation)") {
    std::vector<generator<int>> gens;
    for (int i = 0; i < 20; ++i) gens.push_back(count_from<generator<int>>(i * 10, 2));
    int sum = 0;
    for (auto& g : gens)
        for (int x : g) sum += x;
    // sum of (10i) + (10i + 1) for i in [0, 20)
    CHECK(sum == 2 * 10 * 190 + 20);
}
