// tests/support/tracked.hpp - instrumented value types and counters (thread-safe).
//
// ---------------------------------------------------------------------------
// COUNTERS
// ---------------------------------------------------------------------------
// Every instrumented type reports into ONE process-wide ledger of atomic
// counters, so values may be created, moved and destroyed on any thread (a
// coroutine frame that holds a Tracked parameter may be destroyed by a worker
// thread). The ledger is reset automatically at the start of every
// CPPATLAS_TEST.
//
//     cppatlas::Counts      plain struct of counters (a snapshot)
//     cppatlas::counts()    snapshot of the totals since the last reset
//     cppatlas::CounterScope scope;          // snapshot "now"
//     ...code under test...
//     cppatlas::Counts d = scope.delta();    // what happened since the snapshot
//     CHECK(d.copy_ctor == 0);
//
// `live` is a level, not an event count: counts().live is the number of
// instrumented objects alive right now; delta().live is the net change.
//
// ---------------------------------------------------------------------------
// TYPES  (all have value(), id(), moved_from(), == int, operator<<)
// ---------------------------------------------------------------------------
//   Tracked     default ctor, explicit Tracked(int), copyable, noexcept move.
//   MoveOnly    move-only (copy ctor/assign deleted), noexcept move.
//   NoDefault   no default constructor, otherwise like Tracked. Catches a
//               promise that stores `T value;` instead of std::optional<T>.
//
// Compare against ints, not against temporaries:  CHECK(t == 42);
//
// ---------------------------------------------------------------------------
// LIFETIME ERROR DETECTION (cheap, magic-field based)
// ---------------------------------------------------------------------------
//   bad_destroy        destructor ran on an object that was already destroyed
//                      (a coroutine frame destroyed twice destroys its
//                      parameters twice), or on memory that never held one.
//   use_after_destroy  value() / copy / move FROM a destroyed object (reading a
//                      co_yield-ed value after the frame moved on, a result
//                      stored in a frame that was already destroyed, ...).
// The first error's description is kept in cppatlas::first_lifetime_error().
// AddressSanitizer covers freed memory precisely; these heuristics also work
// without it.
#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <ostream>
#include <sstream>
#include <string>
#include <type_traits>
#include <utility>

#include "trace.hpp"

namespace cppatlas {

struct Counts {
    long default_ctor = 0;
    long value_ctor = 0;
    long copy_ctor = 0;
    long move_ctor = 0;
    long copy_assign = 0;
    long move_assign = 0;
    long dtor = 0;
    long live = 0;
    long bad_destroy = 0;
    long use_after_destroy = 0;

    constexpr long constructions() const noexcept { return default_ctor + value_ctor + copy_ctor + move_ctor; }
    constexpr long copies() const noexcept { return copy_ctor + copy_assign; }
    constexpr long moves() const noexcept { return move_ctor + move_assign; }
    constexpr long lifetime_errors() const noexcept { return bad_destroy + use_after_destroy; }

    friend constexpr Counts operator-(Counts a, const Counts& b) noexcept {
        a.default_ctor -= b.default_ctor;
        a.value_ctor -= b.value_ctor;
        a.copy_ctor -= b.copy_ctor;
        a.move_ctor -= b.move_ctor;
        a.copy_assign -= b.copy_assign;
        a.move_assign -= b.move_assign;
        a.dtor -= b.dtor;
        a.live -= b.live;
        a.bad_destroy -= b.bad_destroy;
        a.use_after_destroy -= b.use_after_destroy;
        return a;
    }
    friend constexpr bool operator==(const Counts&, const Counts&) = default;
};

// "copy_ctor=3 move_ctor=2 dtor=5 live=0" - only non-zero fields (and live).
inline std::string to_string(const Counts& c) {
    std::ostringstream os;
    auto field = [&](const char* name, long v) {
        if (v != 0) os << name << '=' << v << ' ';
    };
    field("default_ctor", c.default_ctor);
    field("value_ctor", c.value_ctor);
    field("copy_ctor", c.copy_ctor);
    field("move_ctor", c.move_ctor);
    field("copy_assign", c.copy_assign);
    field("move_assign", c.move_assign);
    field("dtor", c.dtor);
    os << "live=" << c.live;
    if (c.bad_destroy) os << " bad_destroy=" << c.bad_destroy;
    if (c.use_after_destroy) os << " use_after_destroy=" << c.use_after_destroy;
    return os.str();
}

inline std::ostream& operator<<(std::ostream& os, const Counts& c) { return os << '{' << to_string(c) << '}'; }

namespace detail {

struct Ledger {
    std::atomic<long> default_ctor{0}, value_ctor{0}, copy_ctor{0}, move_ctor{0}, copy_assign{0}, move_assign{0},
        dtor{0}, live{0}, bad_destroy{0}, use_after_destroy{0};
    std::atomic<long> next_id{1};  // never reset, so ids are unique per process
    std::mutex error_mutex;
    std::string first_error;  // guarded by error_mutex
    // set when a leak / lifetime verdict already failed in this test, so the
    // automatic end-of-test checks do not repeat the same diagnosis
    bool reported_live = false;
    bool reported_lifetime = false;
};

inline Ledger& ledger() noexcept {
    static Ledger l;
    return l;
}

inline void bump(std::atomic<long>& c, long by = 1) noexcept { c.fetch_add(by, std::memory_order_relaxed); }

inline constexpr std::uint32_t kLive = 0xA11CE5EDu;
inline constexpr std::uint32_t kDead = 0xDEADBEEFu;

// Volatile accesses so the optimizer cannot drop the "dead" store in a
// destructor (GCC's -flifetime-dse would otherwise remove it).
inline std::uint32_t load_magic(const std::uint32_t& m) noexcept { return *static_cast<const volatile std::uint32_t*>(&m); }
inline void store_magic(std::uint32_t& m, std::uint32_t v) noexcept { *static_cast<volatile std::uint32_t*>(&m) = v; }

inline void record_error(std::atomic<long> Ledger::*field, const char* what, const std::string& detail_text) {
    Ledger& l = ledger();
    bump(l.*field);
    {
        std::lock_guard lock(l.error_mutex);
        if (l.first_error.empty()) l.first_error = detail_text;
    }
    trace::error(what, detail_text);
}

}  // namespace detail

inline Counts counts() noexcept {
    const detail::Ledger& l = detail::ledger();
    Counts c;
    c.default_ctor = l.default_ctor.load();
    c.value_ctor = l.value_ctor.load();
    c.copy_ctor = l.copy_ctor.load();
    c.move_ctor = l.move_ctor.load();
    c.copy_assign = l.copy_assign.load();
    c.move_assign = l.move_assign.load();
    c.dtor = l.dtor.load();
    c.live = l.live.load();
    c.bad_destroy = l.bad_destroy.load();
    c.use_after_destroy = l.use_after_destroy.load();
    return c;
}

// Description of the first lifetime error since the last reset ("" if none).
inline std::string first_lifetime_error() {
    detail::Ledger& l = detail::ledger();
    std::lock_guard lock(l.error_mutex);
    return l.first_error;
}

// Forget recorded lifetime errors (for tests that provoke them on purpose).
inline void clear_lifetime_errors() noexcept {
    detail::Ledger& l = detail::ledger();
    l.bad_destroy = 0;
    l.use_after_destroy = 0;
    {
        std::lock_guard lock(l.error_mutex);
        std::string().swap(l.first_error);  // release the memory too (alloc_check.hpp)
    }
    l.reported_lifetime = false;
}

// Zero ALL counters (including `live`) and forget errors. Called automatically
// at the start of each CPPATLAS_TEST. Do not call it while instrumented objects
// are alive; use CounterScope for baselines.
inline void reset() noexcept {
    detail::Ledger& l = detail::ledger();
    for (std::atomic<long>* c : {&l.default_ctor, &l.value_ctor, &l.copy_ctor, &l.move_ctor, &l.copy_assign,
                                 &l.move_assign, &l.dtor, &l.live, &l.bad_destroy, &l.use_after_destroy})
        c->store(0);
    {
        std::lock_guard lock(l.error_mutex);
        std::string().swap(l.first_error);
    }
    l.reported_live = false;
    l.reported_lifetime = false;
}

// RAII snapshot: delta() is everything that happened since construction (or restart()).
class CounterScope {
public:
    CounterScope() noexcept : start_(counts()) {}
    Counts delta() const noexcept { return counts() - start_; }
    void restart() noexcept { start_ = counts(); }

private:
    Counts start_;
};

// ---------------------------------------------------------------------------
// Instrumented types
// ---------------------------------------------------------------------------

struct TrackedTraits {
    bool default_ctor = true;
    bool copyable = true;
};

namespace detail {
template <TrackedTraits Tr>
struct tracked_name {
    static constexpr const char* value = "Tracked";
};
}  // namespace detail

template <TrackedTraits Tr>
class BasicTracked {
public:
    static constexpr const char* type_name() noexcept { return detail::tracked_name<Tr>::value; }

    BasicTracked() requires(Tr.default_ctor) : value_(0) { born(&detail::Ledger::default_ctor, "default_construct", 0); }

    explicit BasicTracked(int v) : value_(v) { born(&detail::Ledger::value_ctor, "value_construct", 0); }

    BasicTracked(const BasicTracked& o) requires(Tr.copyable) : value_(o.value_), moved_from_(o.moved_from_) {
        o.check_alive("copied from");
        born(&detail::Ledger::copy_ctor, "copy_construct", o.id_);
    }

    BasicTracked(BasicTracked&& o) noexcept : value_(o.value_), moved_from_(o.moved_from_) {
        o.check_alive("moved from");
        born(&detail::Ledger::move_ctor, "move_construct", o.id_);
        o.value_ = kMovedFromValue;
        o.moved_from_ = true;
    }

    BasicTracked& operator=(const BasicTracked& o) requires(Tr.copyable) {
        o.check_alive("copy-assigned from");
        check_alive("copy-assigned to");
        value_ = o.value_;
        moved_from_ = o.moved_from_;
        detail::bump(detail::ledger().copy_assign);
        trace::element("copy_assign", type_name(), id_, this, value_, o.id_);
        return *this;
    }

    BasicTracked& operator=(BasicTracked&& o) noexcept {
        o.check_alive("move-assigned from");
        check_alive("move-assigned to");
        if (this != &o) {
            value_ = o.value_;
            moved_from_ = o.moved_from_;
            o.value_ = kMovedFromValue;
            o.moved_from_ = true;
        }
        detail::bump(detail::ledger().move_assign);
        trace::element("move_assign", type_name(), id_, this, value_, o.id_);
        return *this;
    }

    ~BasicTracked() {
        if (detail::load_magic(magic_) != detail::kLive) {
            detail::record_error(&detail::Ledger::bad_destroy, "bad_destroy",
                                 describe("destructor ran on") +
                                     " that was already destroyed or never constructed (was a coroutine "
                                     "frame destroyed twice?).");
            return;  // do not touch `live`: it was not alive
        }
        detail::store_magic(magic_, detail::kDead);
        detail::Ledger& l = detail::ledger();
        detail::bump(l.dtor);
        detail::bump(l.live, -1);
        trace::element("destroy", type_name(), id_, this, value_);
    }

    int value() const {
        check_alive("read (value())");
        return value_;
    }
    long id() const noexcept { return id_; }
    bool moved_from() const noexcept { return moved_from_; }
    bool looks_alive() const noexcept { return detail::load_magic(magic_) == detail::kLive; }

    friend bool operator==(const BasicTracked& a, int v) { return !a.moved_from_ && a.value() == v; }

    friend std::ostream& operator<<(std::ostream& os, const BasicTracked& t) {
        os << type_name() << '#' << t.id_ << '{';
        if (!t.looks_alive())
            os << "DESTROYED";
        else if (t.moved_from_)
            os << "moved-from";
        else
            os << t.value_;
        return os << '}';
    }

    static constexpr int kMovedFromValue = -1'000'000;

private:
    void born(std::atomic<long> detail::Ledger::*field, const char* ev, long from_id) noexcept {
        detail::Ledger& l = detail::ledger();
        id_ = l.next_id.fetch_add(1, std::memory_order_relaxed);
        detail::store_magic(magic_, detail::kLive);
        detail::bump(l.*field);
        detail::bump(l.live);
        trace::element(ev, type_name(), id_, this, value_, from_id);
    }

    std::string describe(const char* verb) const {
        std::ostringstream os;
        os << verb << " a " << type_name() << " at " << static_cast<const void*>(this);
        return os.str();
    }

    void check_alive(const char* how) const {
        if (detail::load_magic(magic_) != detail::kLive) {
            detail::record_error(&detail::Ledger::use_after_destroy, "use_after_destroy",
                                 describe("a value was") + " " + std::string(how) +
                                     " after it was destroyed (or before it was constructed).");
        }
    }

    int value_;
    bool moved_from_ = false;
    long id_ = 0;
    std::uint32_t magic_ = 0;
};

inline constexpr TrackedTraits kTracked{};
inline constexpr TrackedTraits kMoveOnly{.copyable = false};
inline constexpr TrackedTraits kNoDefault{.default_ctor = false};

namespace detail {
template <> struct tracked_name<kMoveOnly> { static constexpr const char* value = "MoveOnly"; };
template <> struct tracked_name<kNoDefault> { static constexpr const char* value = "NoDefault"; };
}  // namespace detail

using Tracked = BasicTracked<kTracked>;
using MoveOnly = BasicTracked<kMoveOnly>;
using NoDefault = BasicTracked<kNoDefault>;

static_assert(std::is_default_constructible_v<Tracked>);
static_assert(std::is_nothrow_move_constructible_v<Tracked>);
static_assert(std::is_copy_constructible_v<Tracked>);
static_assert(!std::is_convertible_v<int, Tracked>, "Tracked(int) is explicit");
static_assert(!std::is_copy_constructible_v<MoveOnly>);
static_assert(!std::is_copy_assignable_v<MoveOnly>);
static_assert(std::is_nothrow_move_constructible_v<MoveOnly>);
static_assert(!std::is_default_constructible_v<NoDefault>);

}  // namespace cppatlas
