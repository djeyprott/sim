#pragma once
// Word of places: what a cell's people have heard of beyond the land next
// door (conditions and migration design, "Contacts").
//
// People know the land next door. Of places farther off they know only what
// their contacts bring: merchants along the trade links, the officials and
// levies of their own realm, envoys between realms in touch, mercenary bands
// and the lands they came from, and missionaries of a faith. Word weakens at
// each hand it passes through, so a place is known when the best chain of
// word from home to it is strong enough:
//
//   word of next door = 1
//   word along a trade link = value / (value + kWordTrade), value the link's
//     carried value a year (smoothed over about ten years, so word fades as
//     trade stops)
//   word between cells of one realm = 1 (its roads, officials and levies)
//   word of a realm's lands, once word of any of them = 1, and of the lands
//     of every realm it is in touch with (a Relation: neighbours, allies,
//     subjects, recent enemies) = 1 (envoys)
//   word of the lands of a missionary faith, from any of them = 1
//   word between a mercenary band's homeland and its employers' lands = 1
//     while it serves, fading over kBandMemoryYears after
//   word of a place = the largest product of words along a chain to it
//   known: word >= kKnown
//
// Nothing here is saved: it is all read from the state (trade, rule,
// relations, faiths, bands) when migration looks for land.

#include <cstdint>
#include <vector>

#include "histsim/types.hpp"

namespace histsim {

struct World;
struct SimState;

class Contacts {
public:
    // Carried value a year (in people's food a year, at base prices) at
    // which a trade link passes word with even odds: one load a year worth
    // a person's keep.
    static constexpr double kWordTrade = 1.0;
    static constexpr double kKnown = 0.5;
    // A band's word of its employers' lands fades over a generation after
    // it goes home.
    static constexpr double kBandMemoryYears = 30.0;

    Contacts(const World& world, const SimState& state, Tick now);

    // The places within `km` of `from` its people have word of (itself and
    // the land next door included), in no particular order. Uses scratch
    // space, so one Contacts per thread.
    void known_from(CellId from, double km, std::vector<CellId>& out);

    // Word of `to` from `from` (0-1) after the last known_from(from, ...);
    // 0 for places it did not reach.
    [[nodiscard]] double word(CellId to) const;

private:
    const World& world_;
    const SimState& state_;
    // Polities in touch with each polity (Relations), sorted.
    std::vector<std::vector<std::uint32_t>> partners_;
    // Mercenary ties: (polity, home, word), sorted by polity, and the same
    // by home.
    struct Tie {
        std::uint32_t polity = 0;
        CellId home = kInvalidCell;
        double word = 0.0;
    };
    std::vector<Tie> by_polity_, by_home_;
    std::vector<std::uint8_t> missionary_;  // per religion id: a missionary faith
    // Scratch, per query.
    std::vector<double> word_;     // per cell, 0 unless reached
    std::vector<CellId> touched_;  // cells whose word_ is set
    std::vector<std::uint8_t> in_;  // per cell: a candidate this query
};

}  // namespace histsim
