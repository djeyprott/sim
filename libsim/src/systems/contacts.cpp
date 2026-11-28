#include "histsim/systems/contacts.hpp"

#include <algorithm>
#include <queue>
#include <utility>

#include "histsim/content.hpp"
#include "histsim/state.hpp"
#include "histsim/systems/war.hpp"
#include "histsim/world.hpp"

namespace histsim {

Contacts::Contacts(const World& world, const SimState& state, Tick now) : world_(world), state_(state) {
    const SimState& s = state;
    const std::size_t np = s.polities.size();
    partners_.assign(np, {});
    for (const Relation& r : s.relations) {
        if (r.a < np && r.b < np) {
            partners_[r.a].push_back(r.b);
            partners_[r.b].push_back(r.a);
        }
    }
    for (auto& p : partners_) std::sort(p.begin(), p.end());
    for (const MercenaryBand& m : s.mercenaries) {
        double word = 1.0;
        if (m.ended != kNever) {
            const double years = static_cast<double>(now - m.ended) / static_cast<double>(kTicksPerYear);
            word = 1.0 - years / kBandMemoryYears;
        }
        if (word <= 0.0 || m.polity == 0 || m.polity >= np || m.home >= world.cell_count()) continue;
        by_polity_.push_back({m.polity, m.home, word});
    }
    by_home_ = by_polity_;
    auto key_p = [](const Tie& a, const Tie& b) { return a.polity != b.polity ? a.polity < b.polity : a.home < b.home; };
    auto key_h = [](const Tie& a, const Tie& b) { return a.home != b.home ? a.home < b.home : a.polity < b.polity; };
    std::sort(by_polity_.begin(), by_polity_.end(), key_p);
    std::sort(by_home_.begin(), by_home_.end(), key_h);
    missionary_.assign(s.religions.size(), 0);
    const auto& kinds = world.content->religion_kinds;
    for (std::size_t r = 0; r < s.religions.size(); ++r) {
        const Religion& f = s.religions[r];
        if (f.kind < kinds.size() && kinds[f.kind].missionary > 0.0) missionary_[r] = 1;
    }
    word_.assign(world.cell_count(), 0.0);
    in_.assign(world.cell_count(), 0);
}

double Contacts::word(CellId to) const { return to < word_.size() ? word_[to] : 0.0; }

void Contacts::known_from(CellId from, double km, std::vector<CellId>& out) {
    const World& w = world_;
    const SimState& s = state_;
    for (CellId c : touched_) word_[c] = 0.0;
    touched_.clear();
    std::vector<CellId> around;
    cells_within(w, from, km, around);
    for (CellId c : around) in_[c] = 1;
    const bool ruled = s.polity_of.size() == w.cell_count();
    const bool faiths = s.faith_of.size() == w.cell_count();
    auto polity_at = [&](CellId c) -> std::uint32_t {
        if (!ruled) return 0;
        const std::uint32_t p = s.polity_of[c];
        return p != 0 && p < s.polities.size() && s.polities[p].ended == kNever ? p : 0;
    };
    auto faith_at = [&](CellId c) -> std::uint32_t {
        if (!faiths) return 0;
        const std::uint32_t f = s.faith_of[c];
        return f < missionary_.size() && missionary_[f] ? f : 0;
    };
    // The candidates of each realm and missionary faith, for word of all of
    // them at once.
    std::vector<std::pair<std::uint32_t, CellId>> by_polity, by_faith;
    for (CellId c : around) {
        if (const std::uint32_t p = polity_at(c)) by_polity.emplace_back(p, c);
        if (const std::uint32_t f = faith_at(c)) by_faith.emplace_back(f, c);
    }
    std::sort(by_polity.begin(), by_polity.end());
    std::sort(by_faith.begin(), by_faith.end());
    std::vector<std::uint32_t> done_polity, done_faith;

    // Strongest word first; ties by cell, for a fixed order.
    using Entry = std::pair<double, CellId>;
    auto weaker = [](const Entry& a, const Entry& b) { return a.first != b.first ? a.first < b.first : a.second > b.second; };
    std::priority_queue<Entry, std::vector<Entry>, decltype(weaker)> queue(weaker);
    auto relax = [&](CellId c, double v) {
        if (v < kKnown || in_[c] == 0 || v <= word_[c]) return;
        if (word_[c] == 0.0) touched_.push_back(c);
        word_[c] = v;
        queue.emplace(v, c);
    };
    auto all_of = [&](const std::vector<std::pair<std::uint32_t, CellId>>& list, std::uint32_t key, double v) {
        auto it = std::lower_bound(list.begin(), list.end(), std::make_pair(key, CellId{0}));
        for (; it != list.end() && it->first == key; ++it) relax(it->second, v);
    };
    auto first_time = [](std::vector<std::uint32_t>& done, std::uint32_t key) {
        auto it = std::lower_bound(done.begin(), done.end(), key);
        if (it != done.end() && *it == key) return false;
        done.insert(it, key);
        return true;
    };
    relax(from, 1.0);
    for (CellId nb : w.grid.neighbors(from)) relax(nb, 1.0);
    const bool trade = s.route_value.size() == w.trade_edges.size() && !w.trade_edge_begin.empty();
    while (!queue.empty()) {
        const auto [v, c] = queue.top();
        queue.pop();
        if (v < word_[c]) continue;  // stale
        if (trade) {
            for (std::uint32_t e : w.trade_links(c)) {
                const double value = s.route_value[e];
                if (value > 0.0) relax(w.trade_other(e, c), v * value / (value + kWordTrade));
            }
        }
        const std::uint32_t p = polity_at(c);
        if (p != 0) {
            for (CellId nb : w.grid.neighbors(c)) {
                if (polity_at(nb) == p) relax(nb, v);
            }
            if (first_time(done_polity, p)) {
                all_of(by_polity, p, v);
                for (std::uint32_t q : partners_[p]) all_of(by_polity, q, v);
                Tie key{p, 0, 0.0};
                auto it = std::lower_bound(by_polity_.begin(), by_polity_.end(), key,
                                           [](const Tie& a, const Tie& b) { return a.polity < b.polity; });
                for (; it != by_polity_.end() && it->polity == p; ++it) relax(it->home, v * it->word);
            }
        }
        if (const std::uint32_t f = faith_at(c); f != 0 && first_time(done_faith, f)) all_of(by_faith, f, v);
        // A band's homeland hears of its employers' lands.
        Tie key{0, c, 0.0};
        auto it = std::lower_bound(by_home_.begin(), by_home_.end(), key, [](const Tie& a, const Tie& b) { return a.home < b.home; });
        for (; it != by_home_.end() && it->home == c; ++it) all_of(by_polity, it->polity, v * it->word);
    }
    for (CellId c : around) in_[c] = 0;
    out.clear();
    for (CellId c : touched_) {
        if (word_[c] >= kKnown) out.push_back(c);
    }
}

}  // namespace histsim
