// Word of places: next door, along trade, through a realm, from mercenaries.
#include <algorithm>
#include <vector>

#include "histsim/simulation.hpp"
#include "histsim/systems/contacts.hpp"
#include "testing.hpp"

using namespace histsim;

namespace {

struct Start {
    Simulation sim;
    SimState s;
    CellId home = kInvalidCell;
};

// A world at its start, no trade, no realms; a land cell ringed by land.
Start start() {
    WorldParams p;
    p.grid_level = 4;
    Start x{Simulation::create(p), {}, kInvalidCell};
    x.s = x.sim.state();
    const World& w = x.sim.world();
    x.s.route_value.assign(w.trade_edges.size(), 0.0);
    x.s.polity_of.assign(w.cell_count(), 0);
    x.s.polities.assign(1, Polity{});
    for (CellId c = 0; c < w.cell_count() && x.home == kInvalidCell; ++c) {
        if (!w.is_land[c]) continue;
        bool land = true;
        for (CellId nb : w.grid.neighbors(c)) {
            for (CellId nb2 : w.grid.neighbors(nb)) land = land && w.is_land[nb2];
        }
        if (land) x.home = c;
    }
    CHECK(x.home != kInvalidCell);
    return x;
}

bool has(const std::vector<CellId>& v, CellId c) { return std::find(v.begin(), v.end(), c) != v.end(); }

// A cell two steps from `home` (not next door), and the neighbour between.
std::pair<CellId, CellId> two_away(const World& w, CellId home) {
    const auto nbs = w.grid.neighbors(home);
    for (CellId nb : nbs) {
        for (CellId far : w.grid.neighbors(nb)) {
            if (far != home && std::find(nbs.begin(), nbs.end(), far) == nbs.end()) return {nb, far};
        }
    }
    return {kInvalidCell, kInvalidCell};
}

std::uint32_t link(const World& w, CellId a, CellId b) {
    for (std::uint32_t e : w.trade_links(a)) {
        if (w.trade_other(e, a) == b) return e;
    }
    return ~0u;
}

std::uint32_t add_polity(SimState& s, CellId capital) {
    Polity p;
    p.id = static_cast<std::uint32_t>(s.polities.size());
    p.capital = capital;
    s.polities.push_back(p);
    return p.id;
}

}  // namespace

TEST(contacts_people_know_next_door_and_no_farther_without_contacts) {
    Start x = start();
    const World& w = x.sim.world();
    const auto [mid, far] = two_away(w, x.home);
    Contacts contacts(w, x.s, x.s.tick);
    std::vector<CellId> known;
    contacts.known_from(x.home, 2000.0, known);
    CHECK(has(known, x.home));
    for (CellId nb : w.grid.neighbors(x.home)) CHECK(has(known, nb));
    CHECK(!has(known, far));
    CHECK_EQ(known.size(), w.grid.neighbors(x.home).size() + 1);
}

TEST(contacts_word_travels_along_busy_trade_links_and_weakens_with_each_hand) {
    Start x = start();
    const World& w = x.sim.world();
    const auto [mid, far] = two_away(w, x.home);
    const std::uint32_t e1 = link(w, x.home, mid), e2 = link(w, mid, far);
    CHECK(e1 != ~0u && e2 != ~0u);
    // Busy links pass word on.
    x.s.route_value[e1] = 50.0;
    x.s.route_value[e2] = 50.0;
    {
        Contacts contacts(w, x.s, x.s.tick);
        std::vector<CellId> known;
        contacts.known_from(x.home, 2000.0, known);
        CHECK(has(known, far));
        CHECK(contacts.word(far) < 1.0);
    }
    // A thin trickle of trade beyond next door does not carry word.
    x.s.route_value[e1] = 0.5 * Contacts::kWordTrade;
    x.s.route_value[e2] = 0.5 * Contacts::kWordTrade;
    {
        Contacts contacts(w, x.s, x.s.tick);
        std::vector<CellId> known;
        contacts.known_from(x.home, 2000.0, known);
        CHECK(!has(known, far));
    }
}

TEST(contacts_a_realm_knows_its_own_lands_and_those_it_deals_with) {
    Start x = start();
    SimState& s = x.s;
    const World& w = x.sim.world();
    const auto [mid, far] = two_away(w, x.home);
    // A realm holding home and a land beyond it (not next door, not joined).
    const std::uint32_t a = add_polity(s, x.home);
    s.polity_of[x.home] = a;
    s.polity_of[far] = a;
    {
        Contacts contacts(w, s, s.tick);
        std::vector<CellId> known;
        contacts.known_from(x.home, 2000.0, known);
        CHECK(has(known, far));
    }
    // Another realm elsewhere, unknown until the two are in touch.
    CellId other = kInvalidCell;
    for (CellId c = 0; c < w.cell_count() && other == kInvalidCell; ++c) {
        const double km = w.grid.distance_km(x.home, c);
        if (w.is_land[c] && km > 600.0 && km < 1500.0) other = c;
    }
    CHECK(other != kInvalidCell);
    const std::uint32_t b = add_polity(s, other);
    s.polity_of[other] = b;
    {
        Contacts contacts(w, s, s.tick);
        std::vector<CellId> known;
        contacts.known_from(x.home, 2000.0, known);
        CHECK(!has(known, other));
    }
    Relation r;
    r.a = a;
    r.b = b;
    s.relations.push_back(r);
    {
        Contacts contacts(w, s, s.tick);
        std::vector<CellId> known;
        contacts.known_from(x.home, 2000.0, known);
        CHECK(has(known, other));
    }
}

TEST(contacts_mercenaries_bring_word_both_ways_and_it_fades_after_they_go_home) {
    Start x = start();
    SimState& s = x.s;
    const World& w = x.sim.world();
    CellId far = kInvalidCell;
    for (CellId c = 0; c < w.cell_count() && far == kInvalidCell; ++c) {
        const double km = w.grid.distance_km(x.home, c);
        if (w.is_land[c] && km > 600.0 && km < 1500.0) far = c;
    }
    const std::uint32_t a = add_polity(s, x.home);
    s.polity_of[x.home] = a;
    s.mercenaries.push_back({far, 0, a, 1, 500.0, s.tick, kNever});
    {
        Contacts contacts(w, s, s.tick);
        std::vector<CellId> known;
        contacts.known_from(x.home, 2000.0, known);
        CHECK(has(known, far));
        contacts.known_from(far, 2000.0, known);
        CHECK(has(known, x.home));
    }
    // A generation after the band went home, the word is gone.
    s.mercenaries.back().ended = s.tick;
    const Tick later = s.tick + static_cast<Tick>(Contacts::kBandMemoryYears) * kTicksPerYear;
    {
        Contacts contacts(w, s, later);
        std::vector<CellId> known;
        contacts.known_from(x.home, 2000.0, known);
        CHECK(!has(known, far));
    }
}
