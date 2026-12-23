// Owned-target lifetime: replacement from inside the old target, and reentry
// while an owner constructs, relocates or destroys its target. Built twice,
// without and with heap fallback.
#include "tiny_delegate.hpp"
#include "check.hpp"
#include <initializer_list>
#include <new>
#include <type_traits>
#include <utility>

using FP = int (*)();
static int seven() { return 7; }

using Own = tiny::delegate<int(), 64>;
using Sbo = tiny::delegate_sbo<int(), 64>;

// ---- Replacement from inside the old target ----

// Reports its destruction through an external flag, so transferring it after
// the old target died fails a check instead of reading stale bytes.
struct Member {
    bool* alive;
    explicit Member(bool& flag) noexcept : alive(&flag) {}
    Member(const Member& rhs) noexcept : alive(nullptr) { CHECK(!rhs.alive || *rhs.alive); }
    Member(Member&& rhs) noexcept : alive(rhs.alive) {
        CHECK(!alive || *alive);
        rhs.alive = nullptr;
    }
    ~Member() { if (alive) *alive = false; }
    int operator()() const { return 42; }
};

template <std::size_t Padding>
struct Outer {
    char padding[Padding]{};
    Member member;
    Member** exposed;
    Outer(bool& alive, Member** out) noexcept : member(alive), exposed(out) {}
    int operator()() { *exposed = &member; return member(); }
};

template <class D, std::size_t Padding>
static void callableInsideTarget() {
    for (bool move : {false, true}) {
        bool alive = true;
        Member* inside = nullptr;
        D d{Outer<Padding>{alive, &inside}};
        CHECK(d() == 42 && inside && alive);
        CHECK(d.uses_heap() == (sizeof(Outer<Padding>) > D::inline_capacity_bytes()));
        if (move) d = std::move(*inside);
        else d = *inside;
        CHECK(d && d() == 42 && d.uses_inline());
        CHECK(alive == move); // Moved out before, or destroyed after, the transfer.
    }
}

#if TINY_DELEGATE_ENABLE_HEAP_FALLBACK
// A delegate cannot hold its own type inline, so this source is always on the heap.
template <class D>
static void delegateInsideTarget() {
    struct Holder {
        char padding[8]{};
        D member;
        D** exposed;
        Holder(bool& alive, D** out) : member(Member{alive}), exposed(out) {}
        int operator()() { *exposed = &member; return member(); }
    };
    bool alive = true;
    D* inside = nullptr;
    D d{Holder{alive, &inside}};
    CHECK(d.uses_heap() && d() == 42 && inside);
    d = std::move(*inside);
    CHECK(d && d() == 42 && d.uses_inline() && alive);
}
#endif

// ---- Reentry into an owner whose target is in transition ----

struct Counts { int live = 0; int transfers = 0; int conversions = 0; int attempts = 0; };

struct Resource {
    Counts* counts;
    explicit Resource(Counts& c) noexcept : counts(&c) { ++counts->live; }
    Resource(const Resource& rhs) noexcept : counts(rhs.counts) { ++counts->live; ++counts->transfers; }
    Resource(Resource&& rhs) noexcept : counts(rhs.counts) { ++counts->live; ++counts->transfers; }
    ~Resource() { --counts->live; }
    int operator()() const { return 42; }
};

struct Converted {
    Counts* counts;
    operator FP() const noexcept { ++counts->conversions; return &seven; }
};

enum class Action { Reset, Copy, Move, Function, Conversion, MoveAssign, MoveFrom, Borrow };

// The owner is empty and stays empty; a refused source is not even touched.
template <class D>
static void attempt(D& owner, Action action, Counts& counts) {
    ++counts.attempts;
    CHECK(!owner && !owner.uses_inline() && !owner.uses_heap() && !owner.call_if());
    owner.reset();
    Resource source{counts};
    D other{source};
    const Counts before = counts;
    switch (action) {
    case Action::Reset: owner = nullptr; break;
    case Action::Copy: owner = source; break;
    case Action::Move: owner = std::move(source); break;
    case Action::Function: owner = &seven; break;
    case Action::Conversion: owner = Converted{&counts}; break;
    case Action::MoveAssign: owner = std::move(other); break;
    case Action::MoveFrom: {
        D taken{std::move(owner)};
        D assigned{&seven};
        assigned = std::move(owner);
        CHECK(!taken && !assigned);
        owner = &seven; // Moving from the owner must not end its transition.
        break;
    }
    case Action::Borrow:
        if constexpr (std::is_same_v<D, Own>) owner = tiny::borrow(source);
        break;
    }
    CHECK(!owner && !owner.uses_inline() && !owner.uses_heap() && !owner.call_if());
    CHECK(other && other() == 42);
    CHECK(counts.live == before.live && counts.transfers == before.transfers);
    CHECK(counts.conversions == before.conversions);
}

template <class D, std::size_t Padding>
struct OnDestroy {
    char padding[Padding]{};
    D* owner;
    Counts* counts;
    Action action;
    OnDestroy(D& d, Counts& c, Action a) noexcept : owner(&d), counts(&c), action(a) {}
    OnDestroy(OnDestroy&& rhs) noexcept
        : owner(std::exchange(rhs.owner, nullptr)), counts(rhs.counts), action(rhs.action) {}
    ~OnDestroy() { if (owner) attempt(*owner, action, *counts); }
    int operator()() const { return 1; }
};

enum class End { Reset, Function, Callable, Delegate, OwnerDestroyed };

template <class D, std::size_t Padding>
static void reentryFromDestructor() {
    for (Action action : {Action::Reset, Action::Copy, Action::Move, Action::Function,
                          Action::Conversion, Action::MoveAssign, Action::MoveFrom, Action::Borrow}) {
        for (End end : {End::Reset, End::Function, End::Callable, End::Delegate, End::OwnerDestroyed}) {
            Counts counts;
            {
                D d;
                d = OnDestroy<D, Padding>{d, counts, action};
                CHECK(d() == 1 && counts.attempts == 0);
                CHECK(d.uses_heap() == (sizeof(OnDestroy<D, Padding>) > D::inline_capacity_bytes()));
                switch (end) {
                case End::Reset: d.reset(); CHECK(!d); break;
                case End::Function: d = &seven; CHECK(d() == 7); break;
                case End::Callable: d = Resource{counts}; CHECK(d() == 42); break;
                case End::Delegate: d = D{Resource{counts}}; CHECK(d() == 42); break;
                case End::OwnerDestroyed: break;
                }
                CHECK(counts.attempts == (end == End::OwnerDestroyed ? 0 : 1));
                if (end != End::OwnerDestroyed) {
                    d = &seven; // The transition is over: ordinary assignment works.
                    CHECK(d() == 7);
                }
            }
            CHECK(counts.attempts == 1 && counts.live == 0);
        }
    }
}

// Storage whose address is known before the owner inside it is constructed.
template <class D>
union Place {
    D d;
    Place() {}
    ~Place() {}
};

// Attempts from the destructor of the moved-from target.
template <class D>
struct OnRelocate {
    D** owner;
    Counts* counts;
    bool moved_from = false;
    OnRelocate(D** d, Counts& c) noexcept : owner(d), counts(&c) {}
    OnRelocate(const OnRelocate& rhs) noexcept : owner(rhs.owner), counts(rhs.counts) {}
    OnRelocate(OnRelocate&& rhs) noexcept : owner(rhs.owner), counts(rhs.counts) { rhs.moved_from = true; }
    ~OnRelocate() { if (moved_from) attempt(**owner, Action::Function, *counts); }
    int operator()() const { return 1; }
};

template <class D>
static void reentryFromRelocation() {
    Counts counts;
    D* owner = nullptr;
    const OnRelocate<D> target{&owner, counts};
    D source{target};
    CHECK(counts.attempts == 0);

    owner = &source;
    D moved{std::move(source)}; // Into the source owner.
    CHECK(counts.attempts == 1 && !source && moved() == 1);

    Place<D> place;
    owner = &place.d;
    ::new (static_cast<void*>(&place.d)) D{std::move(moved)}; // Into the destination.
    CHECK(counts.attempts == 2 && !moved && place.d() == 1);
    place.d.~D();
    CHECK(counts.live == 0);
}

// Attempts from the constructor of the target being stored.
template <class D, std::size_t Padding>
struct OnConstruct {
    char padding[Padding]{};
    D* owner;
    Counts* counts;
    OnConstruct(D* d, Counts& c) noexcept : owner(d), counts(&c) {}
    OnConstruct(OnConstruct&& rhs) noexcept : owner(rhs.owner), counts(rhs.counts) {
        attempt(*owner, Action::Function, *counts);
    }
    int operator()() const { return 1; }
};

template <class D, std::size_t Padding>
static void reentryFromConstructor() {
    Counts counts;
    Place<D> place;
    ::new (static_cast<void*>(&place.d)) D{OnConstruct<D, Padding>{&place.d, counts}};
    CHECK(counts.attempts == 1 && place.d() == 1 && counts.live == 0);
    place.d.~D();
}

template <class D>
static void family() {
    callableInsideTarget<D, 8>();
    reentryFromDestructor<D, 8>();
    reentryFromRelocation<D>();
    reentryFromConstructor<D, 8>();
#if TINY_DELEGATE_ENABLE_HEAP_FALLBACK
    callableInsideTarget<D, 128>();
    delegateInsideTarget<D>();
    reentryFromDestructor<D, 128>();
    reentryFromConstructor<D, 128>();
#endif
}

int main() {
    family<Own>();
    family<Sbo>();
}
