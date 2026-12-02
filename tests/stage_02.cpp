// Stage 2 - yield-and-iterate
// Spec: https://cppatlas.com/build/coroutines/yield-and-iterate
//
// co_yield hands one value to the consumer and suspends; begin() runs the body
// up to the first co_yield, operator++ up to the next one; the iterator equals
// end() once the body has finished. *it is a T&& to the yielded object, which
// lives (in the frame) until the body resumes. Lvalues are yielded as copies.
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
                   "stage 2 (yield-and-iterate): my::generator<T> needs a nested `promise_type` (stage 1).",
                   my::generator<int>, generator_coroutine_type<V>);

CPPATLAS_PREFLIGHT(move_only, "stage 2 (yield-and-iterate): my::generator<T> must be move-only (stage 1).",
                   my::generator<int>, std::move_constructible<V> && !std::copy_constructible<V>);

CPPATLAS_PREFLIGHT(has_yield_value,
                   "stage 2 (yield-and-iterate): my::generator<T>::promise_type needs `yield_value(T&&)` and "
                   "`yield_value(const T&)` (`co_yield x` calls promise.yield_value(x) and co_awaits the result).",
                   my::generator<Tracked>,
                   requires(typename V::promise_type& p, Tracked t, const Tracked& c) {
                       p.yield_value(std::move(t));
                       p.yield_value(c);
                   });

CPPATLAS_PREFLIGHT(has_begin_end,
                   "stage 2 (yield-and-iterate): my::generator<T> needs `iterator begin()` and an `end()` "
                   "(std::default_sentinel_t is the usual choice), so range-for works.",
                   my::generator<int>,
                   requires(V& g) {
                       g.begin();
                       g.end();
                   });

CPPATLAS_PREFLIGHT(input_range,
                   "stage 2 (yield-and-iterate): my::generator<T> must be a std::ranges::input_range: its "
                   "iterator needs `value_type`, `difference_type`, `T&& operator*() const`, `operator++()`, "
                   "`operator++(int)`, and `it == end()` (and must be movable).",
                   my::generator<int>, std::ranges::input_range<V>);

CPPATLAS_PREFLIGHT(reference_type,
                   "stage 2 (yield-and-iterate): `*it` of a my::generator<T> must be a `T&&` (like "
                   "std::generator<T>): the consumer may move the yielded value out.",
                   my::generator<Tracked>, std::same_as<std::ranges::range_reference_t<V>, Tracked&&>);

}  // namespace preflight

CPPATLAS_STAGE_GATE(preflight::has_promise_type && preflight::move_only && preflight::has_yield_value &&
                    preflight::has_begin_end && preflight::input_range && preflight::reference_type);

namespace {

template <class G>
G count_to(int n) {
    for (int i = 1; i <= n; ++i) co_yield i;
}

template <class G>
G traced(test::order_trace* tr) {
    (*tr)("start");
    co_yield 1;
    (*tr)("after 1");
    co_yield 2;
    (*tr)("after 2");
}

template <class G>
G naturals() {
    for (int i = 0;; ++i) co_yield i;
}

template <class G>
G nothing() {
    co_return;
}

template <class G>
G tracked_values(int n) {
    for (int i = 1; i <= n; ++i) co_yield Tracked(i);  // an rvalue: no copy needed
}

template <class G>
G yield_local(test::order_trace* tr) {
    Tracked local(5);
    co_yield local;  // an lvalue: the consumer gets a copy it may move from
    (*tr)(local == 5 ? "local intact" : "local was moved from");
    local = Tracked(6);
    co_yield local;
}

template <class G>
G move_only_values() {
    co_yield MoveOnly(1);
    co_yield MoveOnly(2);
}

template <class G>
G strings() {
    std::string s = "a";
    for (int i = 0; i < 3; ++i) {
        co_yield s;  // lvalue: yielded as a copy
        s += "b";
    }
    co_yield std::string(40, 'x');  // rvalue, longer than any small-string buffer
}

}  // namespace

CPPATLAS_TEST("range-for sees every yielded value, in order") {
    std::vector<int> got;
    for (int x : count_to<generator<int>>(5)) got.push_back(x);
    CHECK(got == std::vector<int>{1, 2, 3, 4, 5});
}

CPPATLAS_TEST("a generator whose body yields nothing is an empty range") {
    auto g = nothing<generator<int>>();
    INFO("begin() runs the body to its end, so the iterator must already equal end()");
    CHECK(g.begin() == g.end());
}

CPPATLAS_TEST("the body runs lazily, one co_yield at a time") {
    test::order_trace tr;
    auto g = traced<generator<int>>(&tr);
    VERIFY(expect::order(tr.events(), {}, "before begin()", "initial_suspend() must suspend (stage 1)"));
    auto it = g.begin();
    VERIFY(expect::order(tr.events(), {"start"}, "after begin()",
                         "begin() resumes the body, which runs up to its first co_yield and suspends there"));
    REQUIRE(it != g.end());
    CHECK(*it == 1);
    ++it;
    VERIFY(expect::order(tr.events(), {"start", "after 1"}, "after the first ++it",
                         "operator++ resumes the body once: up to the next co_yield"));
    REQUIRE(it != g.end());
    CHECK(*it == 2);
    ++it;
    VERIFY(expect::order(tr.events(), {"start", "after 1", "after 2"}, "after the second ++it"));
    INFO("the body ran off its end, so the iterator must now equal end()");
    CHECK(it == g.end());
}

CPPATLAS_TEST("an infinite generator is fine: the consumer decides when to stop") {
    int sum = 0;
    for (int x : naturals<generator<int>>()) {
        if (x > 100) break;
        sum += x;
    }
    CHECK(sum == 5050);
    // Abandoning the generator in the middle destroys its frame: checked
    // automatically at the end of the test (no leaked allocation).
}

CPPATLAS_TEST("co_yield of an rvalue hands out the object itself: no copies") {
    CounterScope scope;
    int sum = 0;
    for (auto&& t : tracked_values<generator<Tracked>>(4)) sum += t.value();
    CHECK(sum == 10);
    VERIFY(expect::no_copies(scope.delta(), "yielding Tracked(i) and reading it through `auto&&`",
                             "yield_value(T&&) can store a pointer to the argument: it lives in the frame until "
                             "the body resumes. operator* returns static_cast<T&&>(*ptr)."));
}

CPPATLAS_TEST("*it is a T&&: the consumer may move the value out") {
    std::vector<int> got;
    auto g = tracked_values<generator<Tracked>>(3);
    for (auto it = g.begin(); it != g.end(); ++it) {
        Tracked taken = *it;  // moves (T&&)
        got.push_back(taken.value());
    }
    CHECK(got == std::vector<int>{1, 2, 3});
}

CPPATLAS_TEST("a yielded lvalue is copied, so moving from *it does not touch the body's variable") {
    test::order_trace tr;
    std::vector<int> got;
    {
        auto g = yield_local<generator<Tracked>>(&tr);
        for (auto it = g.begin(); it != g.end(); ++it) {
            Tracked taken = *it;  // moves out of whatever *it refers to
            got.push_back(taken.value());
        }
    }
    CHECK(got == std::vector<int>{5, 6});
    VERIFY(expect::order(tr.events(), {"local intact"}, "the body's local after the consumer moved from *it",
                         "yield_value(const T&) must yield a COPY of an lvalue (kept alive until the body "
                         "resumes), not the body's own variable: *it is a T&& and the consumer may move from it."));
}

CPPATLAS_TEST("move-only values can be yielded and moved out") {
    std::vector<int> got;
    auto g = move_only_values<generator<MoveOnly>>();
    for (auto it = g.begin(); it != g.end(); ++it) {
        MoveOnly m = *it;
        got.push_back(m.value());
    }
    CHECK(got == std::vector<int>{1, 2});
}

CPPATLAS_TEST("std::string values: lvalue copies and rvalues") {
    std::vector<std::string> got;
    for (std::string s : strings<generator<std::string>>()) got.push_back(std::move(s));
    CHECK(got == std::vector<std::string>{"a", "ab", "abb", std::string(40, 'x')});
}

CPPATLAS_TEST("a generator works with the ranges library") {
    // ref_view: a view of an lvalue range (piping the generator itself would
    // need move assignment, which is stage 3).
    auto g = count_to<generator<int>>(10);
    int sum = 0;
    for (int x : std::ranges::ref_view(g) | std::views::filter([](int v) { return v % 2 == 0; })) sum += x;
    CHECK(sum == 30);
}

CPPATLAS_TEST("two generators run independently, interleaved") {
    auto a = count_to<generator<int>>(3);
    auto b = count_to<generator<int>>(3);
    auto ia = a.begin();
    auto ib = b.begin();
    std::vector<int> got;
    while (ia != a.end() && ib != b.end()) {
        got.push_back(*ia * 10 + *ib);
        ++ia;
        ++ib;
    }
    CHECK(got == std::vector<int>{11, 22, 33});
}
