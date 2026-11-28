#include "histsim/systems/war.hpp"
#include "histsim/systems/contacts.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

#include "histsim/figures.hpp"
#include "histsim/systems/bondage.hpp"
#include "histsim/systems/diplomacy.hpp"
#include "histsim/systems/people.hpp"
#include "histsim/systems/polity.hpp"
#include "histsim/systems/technology.hpp"

namespace histsim {

namespace {

constexpr std::uint32_t kWarEntity = 0x10000000u;
constexpr std::uint32_t kDeclareEntity = 0x20000000u;
constexpr std::uint32_t kDiplomacyEntity = 0x30000000u;
constexpr std::uint32_t kRaidEntity = 0x40000000u;
constexpr std::uint32_t kAllianceEntity = 0x50000000u;
constexpr std::uint32_t kArmyEntity = 0x60000000u;
constexpr std::uint32_t kLeagueEntity = 0x70000000u;

std::size_t trait_index(const Content& c, const char* id) {
    for (std::size_t t = 0; t < c.traits.size(); ++t) {
        if (c.traits[t].id == id) return t;
    }
    return c.traits.size();
}

double cell_trait(const SimState& s, CellId c, std::size_t t) {
    double sum = 0.0, total = 0.0;
    for (const Cohort& co : s.cohorts_in(c)) {
        sum += static_cast<double>(co.total()) * co.traits[t];
        total += static_cast<double>(co.total());
    }
    return total > 0.0 && t < kMaxTraits ? sum / total : 0.5;
}

bool alive(const SimState& s, std::uint32_t id) {
    return id != 0 && id < s.polities.size() && s.polities[id].ended == kNever;
}

std::uint32_t round_people(double x, RngStream& rng) {
    const double f = std::floor(x);
    return static_cast<std::uint32_t>(f) + (rng.uniform() < x - f ? 1u : 0u);
}

// Kill `share` of the people in a cell (only men 15-49 if `soldiers`).
std::int64_t kill(SimState& s, CellId c, double share, bool soldiers, RngStream& rng) {
    share = std::clamp(share, 0.0, 1.0);
    if (share <= 0.0) return 0;
    std::int64_t dead = 0;
    for (auto i = s.cohort_begin[c]; i < s.cohort_begin[c + 1]; ++i) {
        Cohort& co = s.cohorts[i];
        for (int b = 0; b < kAgeBins; ++b) {
            const bool fighting_age = b >= 3 && b < 10;  // 15-49
            if (soldiers && !fighting_age) continue;
            const std::uint32_t m = std::min(co.male[b], round_people(share * co.male[b], rng));
            co.male[b] -= m;
            dead += m;
            if (!soldiers) {
                const std::uint32_t f = std::min(co.female[b], round_people(share * co.female[b], rng));
                co.female[b] -= f;
                dead += f;
            }
        }
    }
    s.ledger.deaths += dead;
    if (s.war_deaths.size() > c) s.war_deaths[c] += static_cast<std::uint32_t>(dead);
    s.war_deaths_total += dead;
    return dead;
}

// Men of fighting age in a cell.
std::int64_t fighting_men(const SimState& s, CellId c) {
    std::int64_t m = 0;
    for (const Cohort& co : s.cohorts_in(c)) {
        for (int b = 3; b < 10; ++b) m += co.male[b];
    }
    return m;
}

// Move `share` of a cell's people to `to` (appended to `out`).
void flee(SimState& s, CellId from, CellId to, double share, RngStream& rng, std::vector<Cohort>& out) {
    for (auto i = s.cohort_begin[from]; i < s.cohort_begin[from + 1]; ++i) {
        Cohort& co = s.cohorts[i];
        Cohort band = co;
        band.cell = to;
        std::int64_t moved = 0;
        for (int b = 0; b < kAgeBins; ++b) {
            band.female[b] = std::min(co.female[b], round_people(share * co.female[b], rng));
            band.male[b] = std::min(co.male[b], round_people(share * co.male[b], rng));
            co.female[b] -= band.female[b];
            co.male[b] -= band.male[b];
            moved += band.female[b] + band.male[b];
        }
        if (moved > 0) {
            s.ledger.migrants += moved;
            out.push_back(band);
        }
    }
}

std::pair<std::uint32_t, std::uint32_t> ordered(std::uint32_t a, std::uint32_t b) {
    return a < b ? std::pair{a, b} : std::pair{b, a};
}

// Active alliances by polity, as alliance indices in ascending order (so
// sums over a polity's allies add up in the same order as a scan of all
// alliances). Rebuilt or extended whenever alliances change.
struct AllianceIndex {
    std::vector<std::vector<std::uint32_t>> of;
    void build(const SimState& s, std::size_t np) {
        of.assign(np, {});
        for (std::size_t i = 0; i < s.alliances.size(); ++i) {
            const Alliance& a = s.alliances[i];
            if (a.ended != kNever) continue;
            if (a.a < np) of[a.a].push_back(static_cast<std::uint32_t>(i));
            if (a.b < np) of[a.b].push_back(static_cast<std::uint32_t>(i));
        }
    }
    void add(const SimState& s, std::size_t i) {  // a new alliance (the highest index)
        const Alliance& a = s.alliances[i];
        if (a.a < of.size()) of[a.a].push_back(static_cast<std::uint32_t>(i));
        if (a.b < of.size()) of[a.b].push_back(static_cast<std::uint32_t>(i));
    }
    [[nodiscard]] bool allied(const SimState& s, std::uint32_t x, std::uint32_t y) const {
        if (x >= of.size()) return false;
        for (std::uint32_t i : of[x]) {
            const Alliance& a = s.alliances[i];
            if ((a.a == x && a.b == y) || (a.a == y && a.b == x)) return true;
        }
        return false;
    }
};

bool on(const std::vector<std::uint32_t>& side, std::uint32_t p) {
    return std::find(side.begin(), side.end(), p) != side.end();
}

void add_to(std::vector<std::uint32_t>& side, const std::vector<std::uint32_t>& other, std::uint32_t p) {
    if (p != 0 && !on(side, p) && !on(other, p)) side.push_back(p);
}

// Bind `subject` to `overlord`, unless that would make a loop.
bool subjugate(SimState& s, std::uint32_t subject, std::uint32_t overlord, Bond bond, Tick tick) {
    if (subject == overlord || top_overlord(s, overlord) == subject) return false;
    Polity& p = s.polities[subject];
    p.overlord = overlord;
    p.bond = bond;
    p.bond_since = tick;
    for (Alliance& a : s.alliances) {  // subjects keep no alliances of their own
        if (a.ended == kNever && (a.a == subject || a.b == subject)) a.ended = tick;
    }
    s.events.push_back({tick, EventType::Subjugated, p.capital, static_cast<std::int64_t>(subject)});
    return true;
}

struct Armies {
    std::vector<double> levy;      // soldiers
    std::vector<double> strength;  // soldiers x quality
};

Armies raise_armies(const World& w, const SimState& s, const RuleField* given = nullptr) {
    const std::size_t np = s.polities.size();
    Armies a{std::vector<double>(np, 0.0), std::vector<double>(np, 0.0)};
    if (s.polity_of.size() != w.cell_count()) return a;
    const std::size_t i_warfare = trait_index(*w.content, "warfare");
    std::vector<double> reach(np, 0.0);
    for (std::uint32_t id = 1; id < np; ++id) {
        if (alive(s, id)) reach[id] = polity_reach(w, s, id);
    }
    RuleField own;
    if (given == nullptr) own.build(w, s, reach);
    const RuleField& rule = given != nullptr ? *given : own;
    for (CellId c = 0; c < w.cell_count(); ++c) {
        const std::uint32_t id = s.polity_of[c];
        if (id == 0 || !alive(s, id) || s.cell_population[c] == 0) continue;
        const Polity& p = s.polities[id];
        const double control = polity_control(rule.km(w, s, id, c), reach[id]);
        // A province gone its own way in all but name sends few soldiers.
        const std::uint32_t v = s.province_of.size() == w.cell_count() ? s.province_of[c] : 0;
        double sent = 1.0;
        if (v != 0 && v < s.provinces.size() && s.provinces[v].polity == id && s.provinces[v].ended == kNever) {
            const Province& pv = s.provinces[v];
            if (pv.loyalty >= 0.0 && pv.loyalty < PolitySystem::kAutonomyBelow) sent = PolitySystem::kAutonomousLevy;
            // The army law: a royal army raises them whatever the governor
            // keeps back; levies come through him; private armies are his.
            const std::uint8_t law = s.polities[id].laws[Laws::Army];
            if (law >= 1) sent *= (1.0 - pv.held_back) * (law == 2 ? Laws::kPrivateLevy : 1.0);
        }
        sent *= Authority::kAuthorityLevy + (1.0 - Authority::kAuthorityLevy) * s.polities[id].authority;
        a.levy[id] += sent * static_cast<double>(s.cell_population[c]) * control * WarSystem::kLevy *
                      (0.5 + cell_trait(s, c, i_warfare)) * (p.nomadic ? WarSystem::kNomadLevy : 1.0);
    }
    std::vector<double> people(np, 0.0);
    for (CellId c = 0; c < w.cell_count(); ++c) {
        const std::uint32_t id = s.polity_of[c];
        if (id != 0 && id < np) people[id] += static_cast<double>(s.cell_population[c]);
    }
    for (std::uint32_t id = 1; id < np; ++id) {
        if (a.levy[id] <= 0.0) continue;
        const Polity& p = s.polities[id];
        const TechEffects e = technique_effects(w, p.capital, techniques_in(s, p.capital));
        a.strength[id] = a.levy[id] * (1.0 + e.military) *
                         (has_institution(p.institutions, Institution::Army) ? Institutions::kArmyStrength : 1.0);
        // Followers come for the plunder.
        if (p.nomadic) a.strength[id] *= 1.0 + WarSystem::kPlunderStrength * plunder_plenty(p, people[id]);
    }
    // Hired bands fight with their own people's arms.
    for (const MercenaryBand& m : s.mercenaries) {
        if (m.ended != kNever || m.polity == 0 || m.polity >= np || !alive(s, m.polity)) continue;
        const TechEffects e = technique_effects(w, m.home, techniques_in(s, m.home));
        a.strength[m.polity] += m.men * (1.0 + e.military);
    }
    return a;
}

}  // namespace

std::vector<double> polity_strengths(const World& w, const SimState& s) { return raise_armies(w, s).strength; }

std::uint32_t army_at(const SimState& s, CellId c) {
    std::uint32_t best = 0;
    for (std::size_t i = 1; i < s.armies.size(); ++i) {
        const Army& a = s.armies[i];
        if (a.to == kNever && a.cell == c && (best == 0 || a.men > s.armies[best].men)) best = static_cast<std::uint32_t>(i);
    }
    return best;
}

double army_strength(const World& w, const SimState& s, std::uint32_t id) {
    if (id == 0 || id >= s.armies.size()) return 0.0;
    const Army& a = s.armies[id];
    if (a.polity == 0 || a.polity >= s.polities.size()) return 0.0;
    const Polity& p = s.polities[a.polity];
    const TechEffects e = technique_effects(w, p.capital, techniques_in(s, p.capital));
    return a.men * (1.0 + e.military) * (has_institution(p.institutions, Institution::Army) ? Institutions::kArmyStrength : 1.0) *
           general_factor(s, a.polity);
}

bool herder_tribe(const World& w, const SimState& s, std::uint32_t id) {
    if (id == 0 || id >= s.polities.size()) return false;
    const CellId seat = s.polities[id].capital;
    if (polity_has_writing(w, s, id) || (s.city_of.size() > seat && s.city_of[seat] != 0)) return false;
    return s.env.pastoral.size() > seat && s.env.pastoral[seat] >= WarSystem::kHerderTribe;
}

void cells_within(const World& w, CellId start, double km, std::vector<CellId>& out) {
    // Scratch marks (1 = taken, 2 = too far), cleared before returning; one
    // set per thread. The cells come out in the same order as a plain
    // breadth-first search with a membership test.
    thread_local std::vector<std::uint8_t> mark;
    thread_local std::vector<CellId> seen;
    if (mark.size() != w.cell_count()) mark.assign(w.cell_count(), 0);
    seen.clear();
    out.clear();
    out.push_back(start);
    mark[start] = 1;
    seen.push_back(start);
    for (std::size_t i = 0; i < out.size(); ++i) {
        for (CellId nb : w.grid.neighbors(out[i])) {
            if (mark[nb] != 0) continue;
            mark[nb] = w.grid.distance_km(start, nb) > km ? 2 : 1;
            seen.push_back(nb);
            if (mark[nb] == 1) out.push_back(nb);
        }
    }
    for (CellId c : seen) mark[c] = 0;
}

double raid_wealth(const SimState& s, CellId c) {
    if (c >= s.cell_population.size() || s.cell_population[c] == 0) return 0.0;
    const double farming = s.env.farming.empty() ? 0.0 : s.env.farming[c];
    const double pastoral = s.env.pastoral.empty() ? 0.0 : s.env.pastoral[c];
    if (farming < 0.5 || pastoral >= 0.5) return 0.0;
    const double people = static_cast<double>(s.cell_population[c]);
    const double town = s.urban.empty() ? 0.0 : s.urban[c];
    return people * (town + 0.05 * (1.0 - town));
}

std::uint32_t top_overlord(const SimState& s, std::uint32_t id) {
    for (std::size_t guard = 0; guard < s.polities.size() && id != 0 && id < s.polities.size(); ++guard) {
        const std::uint32_t up = s.polities[id].overlord;
        if (up == 0) return id;
        id = up;
    }
    return id;
}

bool allied(const SimState& s, std::uint32_t a, std::uint32_t b) {
    const auto [x, y] = ordered(a, b);
    return std::any_of(s.alliances.begin(), s.alliances.end(),
                       [&](const Alliance& al) { return al.ended == kNever && al.a == x && al.b == y; });
}

std::uint32_t war_between(const SimState& s, std::uint32_t a, std::uint32_t b) {
    for (std::size_t i = 1; i < s.wars.size(); ++i) {
        const War& war = s.wars[i];
        if (war.ended != kNever) continue;
        if ((on(war.attackers, a) && on(war.defenders, b)) || (on(war.attackers, b) && on(war.defenders, a))) {
            return static_cast<std::uint32_t>(i);
        }
    }
    return 0;
}

const char* war_outcome_name(WarOutcome o) {
    switch (o) {
        case WarOutcome::Ongoing: return "under way";
        case WarOutcome::AttackersWon: return "won by the attackers";
        case WarOutcome::DefendersWon: return "won by the defenders";
        case WarOutcome::Stalemate: return "stalemate";
    }
    return "";
}

const char* war_goal_name(WarGoal g) {
    switch (g) {
        case WarGoal::Conquest: return "conquest";
        case WarGoal::Tribute: return "tribute";
        case WarGoal::Independence: return "independence";
        case WarGoal::Succession: return "succession";
    }
    return "";
}

std::uint32_t start_war(const World&, SimState& s, Tick tick, std::uint32_t attacker, std::uint32_t defender,
                        WarGoal goal) {
    if (s.wars.empty()) s.wars.emplace_back();
    War war;
    war.id = static_cast<std::uint32_t>(s.wars.size());
    war.goal = goal;
    war.started = tick;
    war.attackers.push_back(attacker);
    war.defenders.push_back(defender);
    note_war_begun(s, attacker, defender, tick);
    const Polity& d = s.polities[defender];
    // The defender's overlord, allies and vassals stand with it; the
    // attacker's vassals with the attacker. An overlord already at war
    // elsewhere leaves its subject to fend for itself, and is not forgiven.
    if (alive(s, d.overlord) && d.overlord != attacker && d.overlord != s.polities[attacker].overlord) {
        bool elsewhere = false;
        for (std::size_t i = 1; i < s.wars.size() && !elsewhere; ++i) {
            const War& other = s.wars[i];
            elsewhere = other.ended == kNever && (on(other.attackers, d.overlord) || on(other.defenders, d.overlord));
        }
        Relation& r = relation_of(s, defender, d.overlord, tick);
        if (elsewhere) {
            r.trust = std::max(0.0, r.trust - Diplomacy::kAbandonTrust);
            r.opinion = std::max(-1.0, r.opinion - Diplomacy::kAbandonOpinion);
            s.events.push_back({tick, EventType::Abandoned, d.capital,
                                static_cast<std::int64_t>((static_cast<std::uint64_t>(defender) << 32) | d.overlord)});
        } else {
            r.trust = std::min(1.0, r.trust + Diplomacy::kAidTrust);
            add_to(war.defenders, war.attackers, d.overlord);
        }
    }
    for (const Alliance& al : s.alliances) {
        if (al.ended != kNever) continue;
        if (al.a == defender && alive(s, al.b)) add_to(war.defenders, war.attackers, al.b);
        if (al.b == defender && alive(s, al.a)) add_to(war.defenders, war.attackers, al.a);
    }
    for (std::uint32_t id = 1; id < s.polities.size(); ++id) {
        const Polity& p = s.polities[id];
        if (!alive(s, id) || p.bond != Bond::Vassal) continue;
        if (p.overlord == attacker) add_to(war.attackers, war.defenders, id);
        if (p.overlord == defender) add_to(war.defenders, war.attackers, id);
    }
    for (std::uint32_t o : s.polity_of) {
        war.cells_a += o == attacker ? 1 : 0;
        war.cells_d += o == defender ? 1 : 0;
    }
    // A rising finds a foreign backer: the free realm in touch with the
    // overlord that thinks worst of it, if badly enough (or at war with it).
    if (goal == WarGoal::Independence) {
        std::uint32_t backer = 0;
        double worst = Diplomacy::kBackOpinion;
        for (const Relation& r : s.relations) {
            if (r.a != defender && r.b != defender) continue;
            const std::uint32_t q = r.a == defender ? r.b : r.a;
            if (q == attacker || !alive(s, q) || s.polities[q].bond != Bond::None || on(war.defenders, q) || on(war.attackers, q)) {
                continue;
            }
            const double grudge = war_between(s, q, defender) != 0 ? -2.0 : r.opinion;
            if (grudge < worst || (grudge == worst && backer != 0 && q < backer)) worst = grudge, backer = q;
        }
        if (backer != 0) {
            war.patron = backer;
            add_to(war.attackers, war.defenders, backer);
        }
    }
    const std::string& a = s.polities[attacker].name;
    war.name = goal == WarGoal::Independence ? a + " War of Independence"
               : goal == WarGoal::Succession ? "War of the " + d.name + " Succession"
                                             : a + "-" + d.name + " War";
    s.events.push_back({tick, EventType::WarBegan, s.polities[attacker].capital, static_cast<std::int64_t>(war.id)});
    s.wars.push_back(std::move(war));
    return s.wars.back().id;
}

void WarSystem::step(StepContext& ctx) {
    const World& w = ctx.world;
    const Content& content = *w.content;
    SimState& s = ctx.state;
    const std::size_t n = w.cell_count();
    // Grid scale (see World::cell_scale): pushes per level-5 cell of land on
    // finer grids; on coarser ones each cell is several level-5 cells.
    const int pushes_per_cell = static_cast<int>(std::max<std::size_t>(1, w.cells_for(1)));
    const double coarse = std::max(1.0, w.cell_scale() * w.cell_scale());
    if (s.polity_of.size() != n) return;
    if (s.wars.empty()) s.wars.emplace_back();
    s.war_deaths.assign(n, 0);
    s.strife.assign(n, 0);
    for (Polity& p : s.polities) p.plunder *= 1.0 - kPlunderFade;
    s.captives = 0;
    s.raids = 0;
    if (s.last_raid.size() != n) s.last_raid.assign(n, kNever);
    const Tick tick = ctx.tick;
    const std::size_t np = s.polities.size();
    const std::size_t i_warfare = trait_index(content, "warfare");
    const std::size_t ng = content.goods.size();
    const bool have_stocks = s.stocks.size() == n * ng;
    std::vector<Cohort> arrivals;

    // ---- Who rules where, how far, with what armies.
    std::vector<std::vector<CellId>> cells(np);
    for (CellId c = 0; c < n; ++c) {
        if (s.polity_of[c] != 0 && alive(s, s.polity_of[c])) cells[s.polity_of[c]].push_back(c);
    }
    std::vector<double> reach(np, 0.0);
    for (std::uint32_t id = 1; id < np; ++id) {
        if (alive(s, id)) reach[id] = polity_reach(w, s, id);
    }
    RuleField rule;
    rule.build(w, s, reach);
    auto rule_km_of = [&](std::uint32_t id, CellId c) { return rule.km(w, s, id, c); };
    auto control_of = [&](std::uint32_t id, CellId c) {
        return reach[id] > 0.0 ? polity_control(rule_km_of(id, c), reach[id]) : 0.0;
    };
    // Each cell's ruler's control there, for the conditions layer.
    s.conditions.control.assign(n, 0.0f);
    for (std::uint32_t id = 1; id < np; ++id) {
        for (CellId c : cells[id]) s.conditions.control[c] = static_cast<float>(control_of(id, c));
    }
    const double slack = std::max(0.0, kLevel5CellKm * w.cell_scale() - kConquestNearKm);
    const Armies armies = raise_armies(w, s, &rule);
    const std::vector<double> load = admin_loads(w, s, rule, reach);
    // People of each polity at the start of the year, to weigh its losses.
    std::vector<double> people_of(np, 0.0);
    for (std::uint32_t id = 1; id < np; ++id) {
        for (CellId c : cells[id]) people_of[id] += static_cast<double>(s.cell_population[c]);
    }
    // The toll of war on a polity's stability (PolitySystem): losses as a
    // share of its people.
    auto blow = [&](std::uint32_t id, double amount) {
        if (id != 0 && id < np && people_of[id] > 0.0) s.polities[id].shock += amount / people_of[id];
    };
    std::vector<double> power = armies.strength;
    for (std::uint32_t id = 1; id < np; ++id) {
        const Polity& p = s.polities[id];
        if (alive(s, id) && p.bond == Bond::Vassal && alive(s, p.overlord)) {
            power[p.overlord] += kVassalShare * armies.strength[id];
        }
    }
    // Neighbouring polities.
    std::vector<std::vector<std::uint32_t>> borders(np);
    for (CellId c = 0; c < n; ++c) {
        const std::uint32_t a = s.polity_of[c];
        if (a == 0 || !alive(s, a)) continue;
        for (CellId nb : w.grid.neighbors(c)) {
            const std::uint32_t b = s.polity_of[nb];
            if (b != 0 && b != a && alive(s, b)) borders[a].push_back(b);
        }
    }
    for (auto& b : borders) {
        std::sort(b.begin(), b.end());
        b.erase(std::unique(b.begin(), b.end()), b.end());
    }
    update_relations(w, s, tick, borders);

    // ---- The dead free their subjects and leave their alliances; truces run out.
    for (std::uint32_t id = 1; id < np; ++id) {
        Polity& p = s.polities[id];
        if (p.overlord != 0 && (!alive(s, id) || !alive(s, p.overlord))) {
            p.overlord = 0;
            p.bond = Bond::None;
        }
    }
    for (Alliance& a : s.alliances) {
        if (a.ended == kNever && (!alive(s, a.a) || !alive(s, a.b))) a.ended = tick;
    }
    s.truces.erase(std::remove_if(s.truces.begin(), s.truces.end(),
                                  [&](const Truce& t) { return t.until <= tick || !alive(s, t.a) || !alive(s, t.b); }),
                   s.truces.end());

    // ---- Mercenaries: bands go home or are paid; leaders at war hire more.
    if (have_stocks) {
        auto goods_value = [&](CellId c) {
            double v = 0.0;
            for (std::size_t g = 0; g < ng; ++g) v += s.stocks[c * ng + g] * s.prices[c * ng + g];
            return v;
        };
        auto pay = [&](CellId c, double cost) {
            const double v = goods_value(c);
            if (v < cost || v <= 0.0) return false;
            const double keep = 1.0 - cost / v;
            for (std::size_t g = 0; g < ng; ++g) s.stocks[c * ng + g] *= keep;
            return true;
        };
        std::vector<std::uint8_t> serving(n, 0);  // homelands with a band out
        for (MercenaryBand& m : s.mercenaries) {
            if (m.ended != kNever) continue;
            const bool over = !alive(s, m.polity) || m.war == 0 || m.war >= s.wars.size() || s.wars[m.war].ended != kNever;
            if (over || !pay(s.polities[m.polity].capital, m.men * kWage)) {
                m.ended = tick;
                continue;
            }
            serving[m.home] = 1;
        }
        // Bands remembered past a generation are forgotten.
        const Tick forget = static_cast<Tick>(Contacts::kBandMemoryYears * static_cast<double>(kTicksPerYear));
        s.mercenaries.erase(std::remove_if(s.mercenaries.begin(), s.mercenaries.end(),
                                           [&](const MercenaryBand& m) { return m.ended != kNever && tick - m.ended >= forget; }),
                            s.mercenaries.end());
        Contacts contacts(w, s, tick);
        std::vector<CellId> known;
        for (std::size_t wi = 1; wi < s.wars.size(); ++wi) {
            const War& war = s.wars[wi];
            if (war.ended != kNever || war.attackers.empty() || war.defenders.empty()) continue;
            for (int sd = 0; sd < 2; ++sd) {
                const std::uint32_t lead = sd == 0 ? war.attackers.front() : war.defenders.front();
                if (!alive(s, lead) || s.polities[lead].nomadic) continue;
                const CellId seat = s.polities[lead].capital;
                const double budget = kWarChest * goods_value(seat);
                if (budget < kMinBand * kWage) continue;
                auto in_war = [&](std::uint32_t q) {
                    return std::find(war.attackers.begin(), war.attackers.end(), q) != war.attackers.end() ||
                           std::find(war.defenders.begin(), war.defenders.end(), q) != war.defenders.end();
                };
                contacts.known_from(seat, kHireKm, known);
                std::sort(known.begin(), known.end());
                CellId best = kInvalidCell;
                double best_score = 0.0, best_men = 0.0;
                for (CellId d : known) {
                    if (s.cell_population[d] == 0 || serving[d] || !w.is_land[d]) continue;
                    const std::uint32_t q = s.polity_of[d];
                    if (q != 0 && alive(s, q) && (q == lead || top_overlord(s, q) == lead || in_war(q) || in_war(top_overlord(s, q)))) continue;
                    const double warfare = cell_trait(s, d, i_warfare);
                    const double men = kLevy * (0.5 + warfare) * static_cast<double>(s.cell_population[d]);
                    const double score = men * (0.5 + warfare);
                    if (score > best_score) best_score = score, best = d, best_men = men;
                }
                if (best == kInvalidCell) continue;
                const double men = std::min(best_men, budget / kWage);
                if (men < kMinBand || !pay(seat, men * kWage)) continue;
                const Cohort* people = nullptr;
                for (auto i = s.cohort_begin[best]; i < s.cohort_begin[best + 1]; ++i) {
                    if (people == nullptr || s.cohorts[i].total() > people->total()) people = &s.cohorts[i];
                }
                s.mercenaries.push_back({best, people != nullptr ? people->culture : 0u, lead, static_cast<std::uint32_t>(wi), men, tick, kNever});
                serving[best] = 1;
            }
        }
    }

    // Deportation: a conqueror with the means may move a conquered people to
    // its own land that has room for them.
    const bool has_room = s.conditions.room.size() == n;
    auto deport = [&](std::uint32_t conqueror, CellId taken, RngStream& rng) {
        if (!has_room || conqueror == 0 || s.cell_population[taken] == 0) return;
        const Polity& pol = s.polities[conqueror];
        const std::uint32_t root = pol.culture < s.cultures.size() ? s.cultures[pol.culture].root : 0;
        const Cohort* largest = nullptr;
        for (auto i = s.cohort_begin[taken]; i < s.cohort_begin[taken + 1]; ++i) {
            if (largest == nullptr || s.cohorts[i].total() > largest->total()) largest = &s.cohorts[i];
        }
        if (largest == nullptr || largest->culture >= s.cultures.size() || s.cultures[largest->culture].root == root) return;
        const double means = policy_means(w, s, conqueror);
        if (means <= 0.0 || rng.uniform() >= ruler_ambition(s, conqueror) * means) return;
        CellId dest = kInvalidCell;
        double room = 0.0;
        for (CellId c : cells[conqueror]) {
            if (c == taken || s.polity_of[c] != conqueror) continue;
            const double r = s.conditions.room[c];
            if (r > room || (r == room && dest != kInvalidCell && c < dest)) room = r, dest = c;
        }
        if (dest == kInvalidCell || room < 1.0) return;
        const double people = static_cast<double>(s.cell_population[taken]);
        const double share = std::min(kDeportShare, room / people);
        const std::size_t first = arrivals.size();
        const std::uint32_t language = largest->language, culture = largest->culture;
        flee(s, taken, dest, share, rng, arrivals);
        std::int64_t moved = 0;
        for (std::size_t i = first; i < arrivals.size(); ++i) moved += arrivals[i].total();
        if (moved <= 0) return;
        // Unrest where they are put.
        const std::uint32_t v = s.province_of.size() == n ? s.province_of[dest] : 0;
        if (v != 0 && v < s.provinces.size() && s.provinces[v].polity == conqueror && s.provinces[v].ended == kNever) {
            double there = 0.0;
            for (CellId c : cells[conqueror]) {
                if (s.province_of[c] == v) there += static_cast<double>(s.cell_population[c]);
            }
            Province& pv = s.provinces[v];
            pv.unrest = std::min(1.0, pv.unrest + kMovedUnrest * static_cast<double>(moved) / std::max(1.0, there));
        } else {
            double there = 0.0;
            for (CellId c : cells[conqueror]) {
                if (s.province_of.size() != n || s.province_of[c] == 0) there += static_cast<double>(s.cell_population[c]);
            }
            Polity& crown = s.polities[conqueror];
            crown.unrest = std::min(1.0, crown.unrest + kMovedUnrest * static_cast<double>(moved) / std::max(1.0, there));
        }
        if (moved >= MigrationSystem::kFolkRecordPeople) {
            s.migrations.push_back({tick, taken, dest, moved, language, culture, MigrationCause::Deported, 0, conqueror});
            s.events.push_back({tick, EventType::FolkMigration, taken, static_cast<std::int64_t>(s.migrations.size() - 1)});
        }
    };

    // ---- Wars under way.
    std::vector<std::int8_t> side(np, 0);
    if (s.armies.empty()) s.armies.emplace_back();
    auto living = [&](std::uint32_t id) { return id != 0 && id < s.armies.size() && s.armies[id].to == kNever; };
    // Armies of wars ended elsewhere (a people's flight) go home.
    for (Army& a : s.armies) {
        if (a.to == kNever && a.war != 0 && a.war < s.wars.size() && s.wars[a.war].ended != kNever) a.to = s.wars[a.war].ended;
    }
    const double spacing = kLevel5CellKm * w.cell_scale();
    std::vector<int> dist(n, -1);
    std::vector<CellId> queue;
    queue.reserve(n);
    for (std::size_t wi = 1; wi < s.wars.size(); ++wi) {
        War& war = s.wars[wi];
        if (war.ended != kNever) continue;
        const std::uint32_t lead_a = war.attackers.front(), lead_d = war.defenders.front();
        auto finish = [&](WarOutcome outcome) {
            war.ended = tick;
            war.outcome = outcome;
            // The armies go home.
            for (std::uint32_t id : {war.army_a, war.army_d}) {
                if (living(id)) s.armies[id].to = tick;
            }
            if (alive(s, lead_a) && alive(s, lead_d)) {
                note_war_ended(s, lead_a, lead_d, tick);
                const auto [x, y] = ordered(lead_a, lead_d);
                s.truces.push_back({x, y, tick + kTruceYears * kTicksPerYear});
            }
            s.events.push_back({tick, EventType::WarEnded, s.polities[lead_a].capital, static_cast<std::int64_t>(war.id)});
        };
        if (!alive(s, lead_a) || !alive(s, lead_d)) {
            finish(!alive(s, lead_d) && alive(s, lead_a)   ? WarOutcome::AttackersWon
                   : !alive(s, lead_a) && alive(s, lead_d) ? WarOutcome::DefendersWon
                                                           : WarOutcome::Stalemate);
            continue;
        }
        auto prune = [&](std::vector<std::uint32_t>& v) {
            v.erase(std::remove_if(v.begin() + 1, v.end(), [&](std::uint32_t p) { return !alive(s, p); }), v.end());
        };
        prune(war.attackers);
        prune(war.defenders);
        for (std::uint32_t p : war.attackers) side[p] = 1;
        for (std::uint32_t p : war.defenders) side[p] = 2;
        auto side_power = [&](const std::vector<std::uint32_t>& v, bool levy) {
            double total = 0.0;
            for (std::size_t i = 0; i < v.size(); ++i) {
                // The leader's general leads the side.
                total += (i == 0 ? general_factor(s, v[i]) : kAllyShare) * (levy ? armies.levy[v[i]] : power[v[i]]);
            }
            return total;
        };
        double pa = side_power(war.attackers, false), pd = side_power(war.defenders, false);
        RngStream rng = ctx.rng(Stream::War, kWarEntity | war.id);

        // ---- Field armies: raised, marched, fought, worn and fed.
        RngStream arng = ctx.rng(Stream::War, kArmyEntity | war.id);
        auto kill_soldiers = [&](std::uint32_t id, double men) -> std::int64_t {
            if (men <= 0.0 || id == 0 || id >= np) return 0;
            std::int64_t total = 0;
            for (CellId c : cells[id]) {
                if (s.polity_of[c] == id) total += fighting_men(s, c);
            }
            if (total <= 0) return 0;
            const double share = std::min(0.5, men / static_cast<double>(total));
            std::int64_t dead = 0;
            for (CellId c : cells[id]) {
                if (s.polity_of[c] == id) dead += kill(s, c, share, true, arng);
            }
            blow(id, kShockDead * static_cast<double>(dead));
            return dead;
        };
        auto raise = [&](std::uint32_t leader, std::uint32_t last) -> std::uint32_t {
            if (last != 0 && last < s.armies.size() && tick - s.armies[last].to < kReraiseYears * kTicksPerYear) return last;
            const double men = kFieldShare * armies.levy[leader];
            if (men < 1.0) return last;
            const Polity& p = s.polities[leader];
            Army a;
            a.id = static_cast<std::uint32_t>(s.armies.size());
            a.polity = leader;
            a.war = war.id;
            a.general = p.commander != 0 && p.commander < s.commanders.size() ? s.commanders[p.commander].figure : 0;
            a.cell = a.goal = p.capital;
            a.men = a.raised = men;
            a.from = tick;
            s.armies.push_back(a);
            return a.id;
        };
        if (!living(war.army_a)) war.army_a = raise(lead_a, war.army_a);
        if (!living(war.army_d)) war.army_d = raise(lead_d, war.army_d);
        auto in_side = [&](CellId c, std::int8_t mine) {
            const std::uint32_t o = s.polity_of[c];
            return o != 0 && o < np && side[o] == mine;
        };
        // Up to `steps` cells by land toward `goal` (breadth-first from the goal).
        auto step_toward = [&](std::uint32_t id, CellId goal, int steps) {
            Army& a = s.armies[id];
            if (steps <= 0 || goal == a.cell || goal == kInvalidCell || !w.is_land[goal]) return;
            for (CellId c : queue) dist[c] = -1;
            queue.clear();
            dist[goal] = 0;
            queue.push_back(goal);
            for (std::size_t i = 0; i < queue.size() && dist[a.cell] < 0; ++i) {
                for (CellId nb : w.grid.neighbors(queue[i])) {
                    if (dist[nb] >= 0 || !w.is_land[nb]) continue;
                    dist[nb] = dist[queue[i]] + 1;
                    queue.push_back(nb);
                }
            }
            for (int k = 0; k < steps && dist[a.cell] > 0; ++k) {
                CellId next = kInvalidCell;
                for (CellId nb : w.grid.neighbors(a.cell)) {
                    if (dist[nb] >= 0 && dist[nb] < dist[a.cell] && (next == kInvalidCell || nb < next)) next = nb;
                }
                if (next == kInvalidCell) break;
                a.cell = next;
            }
        };
        auto march = [&](std::uint32_t me, std::uint32_t foe, std::int8_t mine, std::uint32_t foe_leader) {
            if (!living(me)) return;
            Army& a = s.armies[me];
            CellId goal = s.polities[foe_leader].capital;
            if (living(foe)) {
                const CellId fc = s.armies[foe].cell;
                if (in_side(fc, mine) || w.grid.distance_km(a.cell, fc) <= kEngageKm) goal = fc;
            }
            a.goal = goal;
            const Polity& p = s.polities[a.polity];
            const double transport = technique_effects(w, p.capital, techniques_in(s, p.capital)).land_transport;
            const double reach_cells = kMarchKm * (p.nomadic ? kNomadMarch : 1.0) * (1.0 + transport) / spacing;
            const double whole = std::floor(reach_cells);
            const int steps = static_cast<int>(whole) + (arng.uniform() < reach_cells - whole ? 1 : 0);
            step_toward(me, goal, steps);
        };
        auto close = [&](CellId x, CellId y) {
            if (x == y) return true;
            for (CellId nb : w.grid.neighbors(x)) {
                if (nb == y) return true;
            }
            return false;
        };
        auto battle = [&]() {
            const std::uint32_t ia = war.army_a, id = war.army_d;
            const double sa = army_strength(w, s, ia), sd = army_strength(w, s, id);
            if (sa + sd <= 0.0) return;
            const bool a_wins = arng.uniform() < sa * sa / (sa * sa + sd * sd);
            const std::uint32_t iw = a_wins ? ia : id, il = a_wins ? id : ia;
            const double sw = a_wins ? sa : sd, sl = a_wins ? sd : sa;
            Army& win = s.armies[iw];
            Army& lose = s.armies[il];
            const double lost_l = kRoutLoss * lose.men;
            const double lost_w = kWinLoss * win.men * std::min(1.0, sw > 0.0 ? sl / sw : 1.0);
            lose.men -= lost_l;
            win.men -= lost_w;
            ++win.victories;
            ++lose.defeats;
            ++(a_wins ? war.wins_a : war.wins_d);
            Battle b;
            b.tick = tick;
            b.cell = lose.cell;
            b.war = war.id;
            b.winner = iw;
            b.loser = il;
            const std::uint32_t wp = win.polity, lp = lose.polity;
            // One after the other: both draw on the army stream, and the order
            // of the operands of + is not fixed (MSVC differs).
            const std::int64_t dead_l = kill_soldiers(lp, lost_l);
            const std::int64_t dead_w = kill_soldiers(wp, lost_w);
            b.dead = dead_l + dead_w;
            war.deaths += b.dead;
            const std::uint32_t mc = s.polities[wp].commander;
            if (mc != 0 && mc < s.commanders.size() && s.commanders[mc].figure == s.armies[iw].general) {
                s.commanders[mc].fame += kFameBattle;
            }
            s.events.push_back({tick, EventType::BattleFought, b.cell, static_cast<std::int64_t>(s.battles.size())});
            s.battles.push_back(b);
            // The beaten army falls back toward its capital.
            step_toward(il, s.polities[lp].capital, 1);
        };
        march(war.army_a, war.army_d, 1, lead_d);
        if (living(war.army_a) && living(war.army_d) && close(s.armies[war.army_a].cell, s.armies[war.army_d].cell)) {
            battle();
        } else {
            march(war.army_d, war.army_a, 2, lead_a);
            if (living(war.army_a) && living(war.army_d) && close(s.armies[war.army_a].cell, s.armies[war.army_d].cell)) battle();
        }
        auto wear = [&](std::uint32_t me, std::int8_t mine) {
            if (!living(me)) return;
            Army& a = s.armies[me];
            const CellId c = a.cell;
            const bool home = in_side(c, mine);
            const auto biome = static_cast<Biome>(w.biome[c]);
            const bool harsh = biome == Biome::Desert || biome == Biome::Tundra || biome == Biome::TropicalRainforest ||
                               biome == Biome::IceSheet;
            const double lost = kAttrition * (home ? kHomeAttrition : 1.0) * (harsh ? kHarshAttrition : 1.0) * a.men;
            a.men -= lost;
            const std::uint32_t mp = a.polity;
            war.deaths += kill_soldiers(mp, lost);
            Army& b = s.armies[me];
            if (home) b.men = std::min(b.raised, b.men + kRefill * b.raised);
            // It lives off the land.
            const double people = static_cast<double>(s.cell_population[c]);
            if (s.env.food_store.size() == n && people > 0.0) {
                const double need = kForage * b.men;
                const double take = std::min(s.env.food_store[c], need);
                s.env.food_store[c] -= take;
                if (need > take) war.deaths += kill(s, c, kForageDeaths * std::min(1.0, (need - take) / people), false, arng);
            }
            const std::uint32_t owner = s.polity_of[c];
            const std::uint32_t v = s.province_of.size() == n ? s.province_of[c] : 0;
            if (v != 0 && v < s.provinces.size()) {
                s.provinces[v].unrest = std::min(1.0, s.provinces[v].unrest + kArmyUnrest);
            } else if (owner != 0 && owner < np) {
                s.polities[owner].unrest = std::min(1.0, s.polities[owner].unrest + kArmyUnrest);
            }
            if (b.men < kBroken * b.raised) b.to = tick;  // it breaks up
        };
        wear(war.army_a, 1);
        wear(war.army_d, 2);
        // A side without a field army fights on with garrisons and levies.
        if (!living(war.army_a)) pa *= kNoArmy;
        if (!living(war.army_d)) pd *= kNoArmy;
        const bool broken = (war.army_a != 0 && !living(war.army_a)) || (war.army_d != 0 && !living(war.army_d));

        // Cells the two sides held at the start of the year (taken cells
        // stay listed; their owner is read as it is now).
        std::vector<CellId> member_cells;
        for (const auto* v : {&war.attackers, &war.defenders}) {
            for (std::uint32_t q : *v) member_cells.insert(member_cells.end(), cells[q].begin(), cells[q].end());
        }
        std::sort(member_cells.begin(), member_cells.end());
        member_cells.erase(std::unique(member_cells.begin(), member_cells.end()), member_cells.end());

        // One push a year by each side: the stronger takes the enemy cell
        // along the front it controls best.
        std::vector<CellId> front_a, front_d;  // cells of each side on the front
        auto push = [&](std::int8_t mine, double ratio) -> bool {
            CellId target = kInvalidCell, from = kInvalidCell;
            double best = -1.0e18;
            // Land is taken where the side's field army is.
            const std::uint32_t mine_army = mine == 1 ? war.army_a : war.army_d;
            const CellId at = living(mine_army) ? s.armies[mine_army].cell : kInvalidCell;
            front_a.clear();
            front_d.clear();
            for (CellId c : member_cells) {
                const std::uint32_t owner = s.polity_of[c];
                if (owner == 0 || side[owner] == 0) continue;
                for (CellId nb : w.grid.neighbors(c)) {
                    const std::uint32_t other = s.polity_of[nb];
                    if (other == 0 || side[other] == 0 || side[other] == side[owner]) continue;
                    (side[owner] == 1 ? front_a : front_d).push_back(c);
                    if (side[owner] == mine && s.cell_population[nb] > 0) {
                        const double ctl = control_of(owner, nb);
                        if (reach[owner] <= 0.0 ||
                            polity_control(std::max(0.0, rule_km_of(owner, nb) - slack), reach[owner]) < kConquestControl) {
                            continue;
                        }
                        const double score = at != kInvalidCell ? -w.grid.distance_km(at, nb) : ctl;
                        if (score > best || (score == best && nb < target)) best = score, target = nb, from = c;
                    }
                }
            }
            if (target == kInvalidCell || ratio <= 1.0) return false;
            if (rng.uniform() >= kSeize * std::min(2.0, ratio - 1.0) / coarse) return false;
            const std::uint32_t loser = s.polity_of[target];
            // A settled realm fighting for tribute wins the field but keeps no land.
            if (mine == 1 && war.goal == WarGoal::Tribute && !s.polities[lead_a].nomadic) {
                blow(loser, kShockLand * static_cast<double>(s.cell_population[target]));
                war.deaths += kill(s, target, kSackDeaths, false, rng);
                s.strife[target] = 2;
                if (at != kInvalidCell && close(at, target)) s.armies[mine_army].cell = target;
                return true;
            }
            // Losing land shakes the loser in proportion to the people lost.
            blow(loser, kShockLand * static_cast<double>(s.cell_population[target]));
            // The sack, and refugees to the nearest cell their side still holds.
            war.deaths += kill(s, target, kSackDeaths, false, rng);
            // Captives carried off to the conquerors' capital.
            {
                const std::uint32_t captor = s.polity_of[from];
                take_captives(s, target, s.polities[captor].capital,
                              captive_share(w, s, captor, target, BondageSystem::kWarCaptives), rng, arrivals);
            }
            CellId refuge = kInvalidCell;
            for (CellId nb : w.grid.neighbors(target)) {
                const std::uint32_t o = s.polity_of[nb];
                if (o != 0 && side[o] == side[loser] && s.cell_population[nb] > 0 &&
                    (refuge == kInvalidCell || s.cell_population[nb] > s.cell_population[refuge])) {
                    refuge = nb;
                }
            }
            if (refuge != kInvalidCell) flee(s, target, refuge, kRefugees, rng, arrivals);
            // Settlers and garrisons from the conquering side move in.
            flee(s, from, target, kConquestSettlers, rng, arrivals);
            const bool restoring = restoration(s, s.polity_of[from], s.polity_of[target]);
            note_land_lost(s, target, s.polity_of[target], tick);
            s.polity_of[target] = s.polity_of[from];
            if (s.polities[s.polity_of[from]].nomadic) s.settling.push_back({from, target, s.polity_of[from]});
            deport(s.polity_of[from], target, rng);
            s.polities[s.polity_of[from]].infamy +=
                (restoring ? Diplomacy::kRestoreInfamy : 1.0) * Diplomacy::kInfamyLand /
                std::max(Diplomacy::kInfamyFloor, static_cast<double>(cells[s.polity_of[from]].size()));
            s.strife[target] = 2;
            // The army moves into what it took.
            if (at != kInvalidCell && close(at, target)) s.armies[mine_army].cell = target;
            return true;
        };
        // On finer grids, as many pushes as cells make up a level-5 cell, so
        // land changes hands at the same pace in km^2.
        for (int k = 0; k < std::clamp(static_cast<int>(pa / pd), 1, kMaxPushes) * pushes_per_cell; ++k) {
            if (push(1, pa / pd)) ++war.cells_taken;
        }
        for (int k = 0; k < std::clamp(static_cast<int>(pd / pa), 1, kMaxPushes) * pushes_per_cell; ++k) {
            if (push(2, pd / pa)) ++war.cells_lost;
        }

        // Battles along the front.
        std::sort(front_a.begin(), front_a.end());
        front_a.erase(std::unique(front_a.begin(), front_a.end()), front_a.end());
        std::sort(front_d.begin(), front_d.end());
        front_d.erase(std::unique(front_d.begin(), front_d.end()), front_d.end());
        if (!front_a.empty() && !front_d.empty()) {
            const double engaged = kEngaged * std::min(side_power(war.attackers, true), side_power(war.defenders, true));
            auto losses = [&](const std::vector<CellId>& front, double dead) {
                std::int64_t men = 0;
                for (CellId c : front) men += fighting_men(s, c);
                if (men <= 0) return;
                const double share = std::min(0.5, dead / static_cast<double>(men));
                for (CellId c : front) {
                    const std::int64_t fallen = kill(s, c, share, true, rng);
                    war.deaths += fallen;
                    blow(s.polity_of[c], kShockDead * static_cast<double>(fallen));
                    if (s.strife[c] == 0) s.strife[c] = 1;
                }
            };
            losses(front_a, kBattleDeaths * engaged * 2.0 * pd / (pa + pd));
            losses(front_d, kBattleDeaths * engaged * 2.0 * pa / (pa + pd));
        }

        // Does it end?
        const CellId cap_a = s.polities[lead_a].capital, cap_d = s.polities[lead_d].capital;
        const double years = static_cast<double>(tick - war.started) / kTicksPerYear;
        WarOutcome outcome = WarOutcome::Ongoing;
        bool capital_fell = false;
        if (side[s.polity_of[cap_d]] == 1) {
            outcome = WarOutcome::AttackersWon;
            capital_fell = true;
        } else if (side[s.polity_of[cap_a]] == 2) {
            outcome = WarOutcome::DefendersWon;
            capital_fell = true;
        } else if (const std::uint32_t lord = s.polities[lead_a].overlord;
                   s.polities[lead_a].bond != Bond::None && lord != 0 && lord == s.polities[lead_d].overlord &&
                   s.polities[lead_d].bond != Bond::None && alive(s, lord) && war.goal != WarGoal::Independence &&
                   rng.uniform() < Diplomacy::kArbitrate) {
            // Their overlord makes them keep the peace.
            outcome = WarOutcome::Stalemate;
            s.events.push_back({tick, EventType::Arbitration, s.polities[lord].capital, static_cast<std::int64_t>(war.id)});
        } else {
            // The war score: land, battles, and armies at the gates.
            const double gained = static_cast<double>(war.cells_taken) - static_cast<double>(war.cells_lost);
            const double land = gained / std::max(1.0, static_cast<double>(gained >= 0.0 ? war.cells_d : war.cells_a));
            const double fights = (static_cast<double>(war.wins_a) - static_cast<double>(war.wins_d)) /
                                  (static_cast<double>(war.wins_a + war.wins_d) + 2.0);
            double gates = 0.0;
            if (living(war.army_a) && close(s.armies[war.army_a].cell, cap_d)) gates += 1.0;
            if (living(war.army_d) && close(s.armies[war.army_d].cell, cap_a)) gates -= 1.0;
            war.score = std::clamp(Diplomacy::kLandScore * land + Diplomacy::kBattleScore * fights +
                                       Diplomacy::kCapitalScore * gates,
                                   -1.0, 1.0);
            const double margin = std::abs(war.score);
            // Exhaustion, or the side the war goes against sues for peace.
            const double tired = kPeace * (1.0 + years / 10.0) * (broken ? kNoArmyPeace : 1.0);
            const double sue = margin >= Diplomacy::kSueScore ? Diplomacy::kSue * margin : 0.0;
            if (rng.uniform() < tired + sue) {
                outcome = war.score > Diplomacy::kWhite    ? WarOutcome::AttackersWon
                          : war.score < -Diplomacy::kWhite ? WarOutcome::DefendersWon
                                                           : WarOutcome::Stalemate;
            }
        }
        for (std::uint32_t p : war.attackers) side[p] = 0;
        for (std::uint32_t p : war.defenders) side[p] = 0;
        if (outcome == WarOutcome::Ongoing) {
            // An ally on the losing side may make a separate peace.
            const double margin = std::abs(war.score);
            if (margin >= Diplomacy::kSeparateScore) {
                std::vector<std::uint32_t>& losing = war.score > 0.0 ? war.defenders : war.attackers;
                const std::vector<std::uint32_t>& winning = war.score > 0.0 ? war.attackers : war.defenders;
                const std::uint32_t leader = losing.front();
                for (std::size_t i = 1; i < losing.size();) {
                    const std::uint32_t ally = losing[i];
                    const Polity& ap = s.polities[ally];
                    const bool bound = (ap.overlord == leader && ap.bond != Bond::None) || s.polities[leader].overlord == ally;
                    if (bound || rng.uniform() >= Diplomacy::kSeparate * (1.0 - 0.5 * opinion_between(s, ally, leader))) {
                        ++i;
                        continue;
                    }
                    Relation& r = relation_of(s, ally, leader, tick);
                    r.trust = std::max(0.0, r.trust - Diplomacy::kBetrayTrust);
                    r.opinion = std::max(-1.0, r.opinion - Diplomacy::kBetrayOpinion);
                    for (Alliance& al : s.alliances) {
                        if (al.ended == kNever && ((al.a == ally && al.b == leader) || (al.a == leader && al.b == ally))) al.ended = tick;
                    }
                    const auto [x, y] = ordered(ally, winning.front());
                    s.truces.push_back({x, y, tick + kTruceYears * kTicksPerYear});
                    s.events.push_back({tick, EventType::Betrayal, ap.capital,
                                        static_cast<std::int64_t>((static_cast<std::uint64_t>(ally) << 32) | leader)});
                    losing.erase(losing.begin() + static_cast<std::ptrdiff_t>(i));
                }
            }
            continue;
        }

        // Terms.
        auto own_cells = [&](std::uint32_t id) {
            std::size_t k = 0;
            for (CellId c = 0; c < n; ++c) k += s.polity_of[c] == id;
            return k;
        };
        auto annex = [&](std::uint32_t loser, std::uint32_t winner) {
            s.polities[winner].infamy += (restoration(s, winner, loser) ? Diplomacy::kRestoreInfamy : 1.0) * Diplomacy::kInfamyRealm;
            for (CellId c = 0; c < n; ++c) {
                if (s.polity_of[c] == loser) s.polity_of[c] = winner;
            }
            s.polities[loser].fate = PolityFate::Conquered;
        };
        const std::uint32_t winner = outcome == WarOutcome::AttackersWon ? lead_a : lead_d;
        const std::uint32_t loser = outcome == WarOutcome::AttackersWon ? lead_d : lead_a;
        // Land taken in this war goes back to those who lost it (who claim it
        // since then), from whoever on the other side holds it now.
        auto give_back = [&](const std::vector<std::uint32_t>& to, const std::vector<std::uint32_t>& from) {
            return return_war_gains(s, war.started, to, from);
        };
        war.terms = capital_fell ? PeaceTerms::None : PeaceTerms::LandKept;
        // The crowns' standing: a defeat costs, more if the capital fell.
        if (outcome != WarOutcome::Stalemate) {
            const double margin = std::max(std::abs(war.score), capital_fell ? 1.0 : 0.0);
            lose_authority(s, loser, Authority::kAuthorityDefeat * margin + (capital_fell ? Authority::kAuthorityCapital : 0.0));
            lose_authority(s, winner, -Authority::kAuthorityVictory);
        }
        if (outcome == WarOutcome::Stalemate) {
            give_back(war.defenders, war.attackers);
            give_back(war.attackers, war.defenders);
            war.terms = war.goal == WarGoal::Succession ? PeaceTerms::Divided : PeaceTerms::WhitePeace;
        } else if (outcome == WarOutcome::DefendersWon && !capital_fell && war.goal != WarGoal::Independence &&
                   war.goal != WarGoal::Succession) {
            war.terms = give_back(war.defenders, war.attackers) ? PeaceTerms::LandReturned : PeaceTerms::LandKept;
        }
        // Allies who saw it through are trusted the more.
        for (const auto* v : {&war.attackers, &war.defenders}) {
            for (std::size_t i = 1; i < v->size(); ++i) {
                if (!alive(s, (*v)[i])) continue;
                Relation& r = relation_of(s, (*v)[i], v->front(), tick);
                r.trust = std::min(1.0, r.trust + Diplomacy::kLoyalTrust);
            }
        }
        if (outcome != WarOutcome::Stalemate) {
            // The generals: fame for the victor, blame for the vanquished.
            auto general_of = [&](std::uint32_t p) -> Commander* {
                const std::uint32_t c = s.polities[p].commander;
                return c != 0 && c < s.commanders.size() ? &s.commanders[c] : nullptr;
            };
            if (Commander* m = general_of(winner)) {
                ++m->victories;
                m->fame += PolitySystem::kFameVictory + (capital_fell ? PolitySystem::kFameCapital : 0.0);
            }
            if (Commander* m = general_of(loser)) {
                ++m->defeats;
                m->fame = std::max(0.0, m->fame - PolitySystem::kFameDefeat);
                RngStream blame = ctx.rng(Stream::War, kWarEntity | 0x04000000u | war.id);
                if (blame.uniform() < PolitySystem::kDismiss) {
                    m->to = tick;
                    s.polities[loser].commander = 0;
                }
            }
            s.polities[loser].shock += kShockDefeat;
            s.polities[winner].shock = std::max(0.0, s.polities[winner].shock - kVictoryRelief);
            if (war.goal == WarGoal::Succession) {
                // The victor rules the whole realm: the claimant from the old
                // capital, or the crown takes back the claimant's land.
                if (winner == lead_a) {
                    const CellId seat = s.polities[lead_d].capital;
                    annex(lead_d, lead_a);
                    s.polities[lead_a].capital = seat;
                } else {
                    annex(lead_a, lead_d);
                }
                s.polities[winner].infamy = std::max(0.0, s.polities[winner].infamy - Diplomacy::kInfamyRealm);
                s.polities[loser].fate = PolityFate::Absorbed;
                s.polities[lead_a].pretender_to = 0;
                for (Polity& q : s.polities) {  // the loser's subjects serve the victor
                    if (q.overlord == loser && q.ended == kNever) q.overlord = winner;
                }
                war.terms = PeaceTerms::Throne;
            } else if (war.goal == WarGoal::Independence) {
                if (winner == lead_a) {
                    // All who rose with it go free; a foreign backer may ask its price.
                    for (std::uint32_t q : war.attackers) {
                        Polity& rebel = s.polities[q];
                        if (rebel.overlord == lead_d) {
                            rebel.overlord = 0, rebel.bond = Bond::None;
                            lose_authority(s, lead_d, Authority::kAuthoritySubject);
                        }
                    }
                    war.terms = PeaceTerms::Independence;
                    if (alive(s, war.patron) && s.polities[war.patron].bond == Bond::None && rng.uniform() < Diplomacy::kPatronTribute) {
                        for (std::uint32_t q : war.attackers) {
                            if (q != war.patron && alive(s, q) && s.polities[q].bond == Bond::None && q != lead_d) {
                                subjugate(s, q, war.patron, Bond::Tributary, tick);
                            }
                        }
                    }
                } else if (own_cells(lead_a) <= w.cells_for(kAnnexBelowCells) ||
                           (s.polities[lead_a].bond == Bond::None && s.polities[lead_a].parent == lead_d)) {
                    // A small rebel, or a province that broke away, is taken back whole.
                    annex(lead_a, lead_d);
                    war.terms = PeaceTerms::Annexed;
                } else {
                    subjugate(s, lead_a, lead_d, Bond::Vassal, tick);
                    war.terms = PeaceTerms::Vassalage;
                }
            } else if (winner == lead_a && war.goal == WarGoal::Tribute &&
                       (capital_fell || war.score >= Diplomacy::kTributeScore)) {
                Polity& nomads = s.polities[lead_a];
                const CellId seat = s.polities[lead_d].capital;
                const bool civilised = polity_has_writing(w, s, lead_d) || s.city_of[seat] != 0;
                if (capital_fell && nomads.nomadic && civilised &&
                    power[lead_a] >= kConquestDynastyRatio * power[lead_d]) {
                    // A conquest dynasty: the nomads rule the state from its capital.
                    annex(lead_d, lead_a);
                    // The horde comes with them.
                    RngStream horde = ctx.rng(Stream::War, kWarEntity | 0x08000000u | war.id);
                    flee(s, nomads.capital, seat, kDynastyHerders, horde, arrivals);
                    nomads.capital = seat;
                    nomads.settling_since = tick;
                    s.events.push_back({tick, EventType::ConquestDynasty, seat, static_cast<std::int64_t>(lead_a)});
                    war.terms = PeaceTerms::Dynasty;
                } else if (!nomads.nomadic || nomad_reach_factor(w, s, lead_a) >= PolitySystem::kNomadReach) {
                    // Herder tribes join the confederation as clans; others pay.
                    // (Riders without bronze arms take plunder, not subjects.)
                    const Bond bond = nomads.nomadic && herder_tribe(w, s, lead_d) ? Bond::Vassal : Bond::Tributary;
                    if (subjugate(s, lead_d, lead_a, bond, tick)) {
                        war.terms = bond == Bond::Vassal ? PeaceTerms::Vassalage : PeaceTerms::Tribute;
                    }
                }
            } else if (winner == lead_a && capital_fell && s.polities[winner].bond != Bond::None) {
                // A subject makes no vassals of its own: a small realm it takes whole.
                if (own_cells(loser) <= w.cells_for(kAnnexBelowCells)) {
                    annex(loser, winner);
                    war.terms = PeaceTerms::Annexed;
                }
            } else if (winner == lead_a && capital_fell) {
                if (own_cells(loser) <= w.cells_for(kAnnexBelowCells)) {
                    annex(loser, winner);
                    war.terms = PeaceTerms::Annexed;
                } else {
                    subjugate(s, loser, winner, Bond::Vassal, tick);
                    s.polities[winner].infamy += Diplomacy::kInfamyRealm;
                    war.terms = PeaceTerms::Vassalage;
                }
            }
        }
        finish(outcome);
    }

    // ---- Subjects: tribute, rebellion, withheld tribute, absorption.
    std::vector<std::uint8_t> fighting(np, 0);
    for (std::size_t wi = 1; wi < s.wars.size(); ++wi) {
        const War& war = s.wars[wi];
        if (war.ended != kNever) continue;
        for (std::uint32_t q : war.attackers) fighting[q] = 1;
        for (std::uint32_t q : war.defenders) fighting[q] = 1;
    }
    // The hold `lord` has (or would have) over `id`: what it can bring to its
    // seat, less when it is busy elsewhere or has failed its subjects.
    auto hold_over = [&](std::uint32_t lord, std::uint32_t id) {
        const Polity& p = s.polities[id];
        const double rival = power[lord] - (p.overlord == lord && p.bond == Bond::Vassal ? kVassalShare * armies.strength[id] : 0.0);
        const bool distracted = fighting[lord] && war_between(s, id, lord) == 0;
        return rival * std::clamp(control_of(lord, p.capital) / Diplomacy::kProjection, Diplomacy::kMinHold, 1.0) *
               (distracted ? Diplomacy::kDistracted : 1.0) * (0.5 + trust_between(s, id, lord)) *
               (0.5 + 0.5 * s.polities[lord].authority);
    };
    auto new_reign = [&](std::uint32_t id) {
        const std::uint32_t k = s.polities[id].ruler;
        return k != 0 && k < s.rulers.size() && s.rulers[k].reign_start + kTicksPerYear > tick;
    };
    auto unrest_of = [&](std::uint32_t id, std::uint32_t lord) {
        const Polity& p = s.polities[id];
        const Polity& o = s.polities[lord];
        return std::clamp((1.0 - opinion_between(s, id, lord)) *
                              (s.cultures[p.culture].root != s.cultures[o.culture].root ? Diplomacy::kForeign : 1.0) *
                              (p.religion != o.religion ? Diplomacy::kForeign : 1.0) *
                              (new_reign(id) || new_reign(lord) ? Diplomacy::kNewReign : 1.0),
                          Diplomacy::kMinUnrest, Diplomacy::kMaxUnrest);
    };
    // Leagues: subjects of one overlord who resent it rise together.
    std::vector<std::uint8_t> risen(np, 0);
    {
        std::vector<std::vector<std::uint32_t>> restive(np);
        for (std::uint32_t id = 1; id < np; ++id) {
            const Polity& p = s.polities[id];
            if (!alive(s, id) || p.bond == Bond::None || !alive(s, p.overlord) || war_between(s, id, p.overlord) != 0) continue;
            if (opinion_between(s, id, p.overlord) < Diplomacy::kLeagueOpinion &&
                armies.strength[id] >= Diplomacy::kLeagueShare * hold_over(p.overlord, id)) {
                restive[p.overlord].push_back(id);
            }
        }
        for (std::uint32_t lord = 1; lord < np; ++lord) {
            const auto& league = restive[lord];
            if (league.size() < 2 || !alive(s, lord)) continue;
            std::uint32_t lead = league.front();
            double together = 0.0, unrest = 0.0;
            for (std::uint32_t q : league) {
                together += armies.strength[q];
                unrest += unrest_of(q, lord);
                if (armies.strength[q] > armies.strength[lead]) lead = q;
            }
            unrest /= static_cast<double>(league.size());
            const double hold = hold_over(lord, lead);
            if (together < Diplomacy::kRebelHold * hold) continue;
            RngStream rng = ctx.rng(Stream::War, kLeagueEntity | lord);
            if (together >= Diplomacy::kLeagueYieldRatio * hold && rng.uniform() < Diplomacy::kLeagueYield) {
                // The overlord lets them go rather than fight them all.
                for (std::uint32_t q : league) {
                    s.polities[q].overlord = 0;
                    s.polities[q].bond = Bond::None;
                    risen[q] = 1;
                    lose_authority(s, lord, Authority::kAuthoritySubject);
                }
                s.events.push_back({tick, EventType::OverlordYields, s.polities[lord].capital,
                                    static_cast<std::int64_t>((static_cast<std::uint64_t>(lord) << 32) | lead)});
                continue;
            }
            if (rng.uniform() >= Diplomacy::kLeagueRise * unrest) continue;
            const std::uint32_t wid = start_war(w, s, tick, lead, lord, WarGoal::Independence);
            for (std::uint32_t q : league) {
                risen[q] = 1;
                if (q != lead) add_to(s.wars[wid].attackers, s.wars[wid].defenders, q);
            }
            s.events.push_back({tick, EventType::SubjectsRise, s.polities[lead].capital, static_cast<std::int64_t>(wid)});
        }
    }
    for (std::uint32_t id = 1; id < np; ++id) {
        Polity& p = s.polities[id];
        if (!alive(s, id) || p.bond == Bond::None || !alive(s, p.overlord) || risen[id]) continue;
        const std::uint32_t lord = p.overlord;
        if (have_stocks) {
            const CellId from = p.capital, to = s.polities[lord].capital;
            for (std::size_t g = 0; g < ng; ++g) {
                if (g == content.food_good) continue;
                const double q = kTribute * s.stocks[from * ng + g];
                s.stocks[from * ng + g] -= q;
                s.stocks[to * ng + g] += q;
                s.polities[lord].plunder += q * content.goods[g].base_price;
            }
        }
        // Grain too: a share of the subject's stores goes to the overlord's
        // capital (the state's granaries).
        if (s.env.food_store.size() == n) {
            const double q = kTribute * s.env.food_store[p.capital];
            s.env.food_store[p.capital] -= q;
            if (s.food_taken.size() == n) s.food_taken[p.capital] += q;
            s.env.food_store[s.polities[lord].capital] += q;
        }
        RngStream rng = ctx.rng(Stream::War, kDiplomacyEntity | id);
        const double opinion = opinion_between(s, id, lord);
        const bool at_war_with_lord = war_between(s, id, lord) != 0;
        const double hold = hold_over(lord, id);
        const Polity& o = s.polities[lord];
        const double unrest = std::clamp((1.0 - opinion) *
                              (s.cultures[p.culture].root != s.cultures[o.culture].root ? Diplomacy::kForeign : 1.0) *
                              (p.religion != o.religion ? Diplomacy::kForeign : 1.0) *
                              (new_reign(id) || new_reign(lord) ? Diplomacy::kNewReign : 1.0),
                                         Diplomacy::kMinUnrest, Diplomacy::kMaxUnrest);
        const double draw = rng.uniform();
        if (armies.strength[id] >= Diplomacy::kRebelHold * hold && !at_war_with_lord) {
            if (draw < kRebellion * unrest) start_war(w, s, tick, id, lord, WarGoal::Independence);
        } else if (p.bond == Bond::Tributary && armies.strength[id] >= Diplomacy::kWithholdRatio * hold && !at_war_with_lord) {
            if (draw < Diplomacy::kWithhold * unrest) {
                // The tribute stops; the overlord may come to collect it.
                Relation& r = relation_of(s, id, lord, tick);
                r.withheld = tick;
                r.withheld_by = id;
                r.opinion = std::max(-1.0, r.opinion - Diplomacy::kWithheldShock);
                p.overlord = 0;
                p.bond = Bond::None;
                lose_authority(s, lord, Authority::kAuthoritySubject);
                s.events.push_back({tick, EventType::TributeWithheld, p.capital,
                                    static_cast<std::int64_t>((static_cast<std::uint64_t>(id) << 32) | lord)});
            }
        } else if (p.bond == Bond::Vassal && war_between(s, id, lord) == 0 &&
                   // Distance counted as for conquest (less the cell spacing beyond
                   // kConquestNearKm), so a bordering vassal can be held at any grid level.
                   ((polity_control(std::max(0.0, rule_km_of(lord, p.capital) - slack), reach[lord]) >= kAbsorbControl &&
                     draw < kAbsorb) ||
                    // A herder clan bordering its confederation merges into it.
                    (s.polities[lord].nomadic && herder_tribe(w, s, id) &&
                     std::binary_search(borders[id].begin(), borders[id].end(), lord) && draw < kClanAbsorb))) {
            for (CellId c : cells[id]) {
                if (s.polity_of[c] == id) s.polity_of[c] = lord;
            }
            for (std::uint32_t q = 1; q < np; ++q) {  // its own subjects pass to the overlord
                if (s.polities[q].overlord == id) s.polities[q].overlord = lord;
            }
            p.overlord = 0;
            p.bond = Bond::None;
            p.fate = PolityFate::Absorbed;
            s.events.push_back({tick, EventType::Absorbed, p.capital, static_cast<std::int64_t>(id)});
        }
    }

    // ---- Alliances lapse, and threatened polities seek allies.
    for (std::size_t i = 0; i < s.alliances.size(); ++i) {
        Alliance& a = s.alliances[i];
        if (a.ended != kNever) continue;
        RngStream rng = ctx.rng(Stream::War, kAllianceEntity | static_cast<std::uint32_t>(i));
        if (rng.uniform() < kAllianceEnd || war_between(s, a.a, a.b) != 0) a.ended = tick;
    }
    std::vector<std::size_t> ally_count(np, 0);
    for (const Alliance& a : s.alliances) {
        if (a.ended == kNever) ++ally_count[a.a], ++ally_count[a.b];
    }
    AllianceIndex allies;
    allies.build(s, np);
    for (std::uint32_t id = 1; id < np; ++id) {
        if (!alive(s, id) || s.polities[id].bond != Bond::None || ally_count[id] >= kMaxAllies) continue;
        std::uint32_t threat = 0;
        for (std::uint32_t b : borders[id]) {
            const bool menacing = power[b] > kThreat * power[id] ||
                                  (s.polities[b].infamy >= Diplomacy::kInfamous && power[b] > power[id]);
            if (menacing && !allies.allied(s, id, b) && (threat == 0 || power[b] > power[threat])) {
                threat = b;
            }
        }
        if (threat == 0) continue;
        // The best partner: a neighbour of either, strongest, related culture first.
        const std::uint32_t root = s.cultures[s.polities[id].culture].root;
        std::uint32_t partner = 0;
        double best = 0.0;
        for (const auto* list : {&borders[id], &borders[threat]}) {
            for (std::uint32_t b : *list) {
                if (b == id || b == threat || s.polities[b].bond != Bond::None || ally_count[b] >= kMaxAllies) continue;
                if (allies.allied(s, id, b) || allies.allied(s, threat, b) || war_between(s, id, b) != 0) continue;
                const double score = power[b] * (s.cultures[s.polities[b].culture].root == root ? 2.0 : 1.0) *
                                     (1.0 + opinion_between(s, id, b)) * (0.5 + trust_between(s, id, b));
                if (score > best || (score == best && b < partner)) best = score, partner = b;
            }
        }
        if (partner == 0) {
            // No ally to be had: perhaps better to pay than to be conquered.
            const Polity& p = s.polities[id];
            const Polity& t = s.polities[threat];
            if (p.nomadic || t.bond != Bond::None || war_between(s, id, threat) != 0 || !polity_has_writing(w, s, threat) ||
                load[threat] >= admin_capacity(w, s, threat)) {
                continue;
            }
            const double brought = power[threat] * std::min(1.0, control_of(threat, p.capital) / Diplomacy::kProjection);
            if (brought < Diplomacy::kSubmitRatio * power[id]) continue;
            RngStream rng = ctx.rng(Stream::War, kAllianceEntity | 0x04000000u | id);
            const bool kin = s.cultures[p.culture].root == s.cultures[t.culture].root;
            if (rng.uniform() < Diplomacy::kSubmit * (1.0 + opinion_between(s, id, threat)) * (kin ? Diplomacy::kKinSubmit : 1.0) &&
                subjugate(s, id, threat, Bond::Tributary, tick)) {
                s.events.back().type = EventType::Submitted;
                ++ally_count[id];  // bound now; it seeks no allies
            }
            continue;
        }
        RngStream rng = ctx.rng(Stream::War, kAllianceEntity | 0x08000000u | id);
        const bool related = s.cultures[s.polities[partner].culture].root == root;
        if (rng.uniform() < kAlliance * (related ? 2.0 : 1.0) * (1.0 + s.polities[threat].infamy)) {
            const auto [x, y] = ordered(id, partner);
            s.alliances.push_back({x, y, tick, kNever});
            allies.add(s, s.alliances.size() - 1);
            ++ally_count[x];
            ++ally_count[y];
            s.events.push_back({tick, EventType::AllianceFormed, s.polities[id].capital,
                                static_cast<std::int64_t>(s.alliances.size() - 1)});
        }
    }

    // ---- New wars: a free polity may attack a neighbour it far outmatches.
    std::vector<std::uint8_t> busy(np, 0);
    for (std::size_t wi = 1; wi < s.wars.size(); ++wi) {
        const War& war = s.wars[wi];
        if (war.ended != kNever) continue;
        for (std::uint32_t p : war.attackers) busy[p] = 1;
        for (std::uint32_t p : war.defenders) busy[p] = 1;
    }
    // Truces in force, as sorted pairs.
    std::vector<std::pair<std::uint32_t, std::uint32_t>> truced;
    for (const Truce& t : s.truces) truced.emplace_back(t.a, t.b);
    std::sort(truced.begin(), truced.end());
    for (std::uint32_t id = 1; id < np; ++id) {
        const Polity& p = s.polities[id];
        if (!alive(s, id) || busy[id] || borders[id].empty()) continue;
        // A tributary may fight another subject, if its overlord lets it.
        const bool subject = p.bond != Bond::None;
        if (subject && (p.bond != Bond::Tributary || !alive(s, p.overlord) ||
                        hold_over(p.overlord, id) >= Diplomacy::kArbiter * armies.strength[id])) {
            continue;
        }
        RngStream rng = ctx.rng(Stream::War, kDeclareEntity | id);
        const double warfare = cell_trait(s, p.capital, i_warfare);
        for (std::uint32_t b : borders[id]) {
            if (busy[b] || top_overlord(s, b) == id || allies.allied(s, id, b) ||
                std::binary_search(truced.begin(), truced.end(), std::pair{std::min(id, b), std::max(id, b)})) {
                continue;
            }
            if (subject && (s.polities[b].bond == Bond::None || b == p.overlord)) continue;
            const Polity& q = s.polities[b];
            double defence = power[b];
            if (alive(s, q.overlord) && q.overlord != p.overlord) defence += kAllyShare * power[q.overlord];
            for (std::uint32_t i : allies.of[b]) {
                const Alliance& al = s.alliances[i];
                defence += kAllyShare * power[al.a == b ? al.b : al.a];
            }
            // What it can bring to bear at the enemy's capital.
            const double bring = std::clamp(control_of(id, q.capital) / Diplomacy::kProjection, Diplomacy::kMinProjection, 1.0);
            const double ratio = defence > 0.0 ? power[id] * bring / defence : 0.0;
            if (ratio < kDeclareRatio) continue;
            const double mood = (cause_for_war(s, id, b) ? Diplomacy::kCause : Diplomacy::kNoCause) *
                                (1.0 - Diplomacy::kOpinionWeight * opinion_between(s, id, b));
            // A martial ruler is readier for war, a peaceable one less so; an
            // ambitious one more again.
            const std::uint32_t king = s.polities[id].ruler;
            const double martial = king != 0 && king < s.rulers.size() ? s.rulers[king].martial : 0.5;
            const double ambition = trait_factor(reigning_person(s, id), &Figure::ambition);
            if (rng.uniform() < kDeclare * (0.5 + warfare) * (0.5 + martial) * ambition * std::min(2.0, ratio - 1.0) * mood) {
                // Nomads raid farmers for tribute; a realm that cannot run more
                // land fights for tribute too.
                const bool tribute = (p.nomadic && !q.nomadic) || tribute_withheld(s, id, b) ||
                                     load[id] >= PolitySystem::kTributeLoad * admin_capacity(w, s, id);
                start_war(w, s, tick, id, b, tribute ? WarGoal::Tribute : WarGoal::Conquest);
                busy[id] = busy[b] = 1;
                break;
            }
        }
    }

    // ---- Nomad raids on the richest settled farmers within reach.
    std::vector<CellId> around;
    for (std::uint32_t id = 1; id < np; ++id) {
        const Polity& p = s.polities[id];
        if (!alive(s, id) || !p.nomadic || p.bond != Bond::None) continue;
        RngStream rng = ctx.rng(Stream::War, kRaidEntity | id);
        if (rng.uniform() >= kRaid) continue;
        CellId target = kInvalidCell;
        double richest = 0.0;
        for (CellId c : cells[id]) {
            cells_within(w, c, kRaidKm, around);
            for (CellId nb : around) {
                const std::uint32_t owner = s.polity_of[nb];
                if (owner == id) continue;
                if (owner != 0 && (s.polities[owner].nomadic || top_overlord(s, owner) == id || allies.allied(s, id, owner))) {
                    continue;
                }
                const double wealth = raid_wealth(s, nb);
                if (wealth > richest || (wealth == richest && wealth > 0.0 && nb < target)) {
                    richest = wealth;
                    target = nb;
                }
            }
        }
        if (target == kInvalidCell) continue;
        const std::uint32_t owner = s.polity_of[target];
        // A raid strikes the target's hinterland (the cell itself at level 5).
        std::vector<CellId> struck;
        double struck_people = 0.0;
        w.for_hinterland(target, [&](CellId h) {
            if (h != target && (s.polity_of[h] != owner || s.cell_population[h] == 0)) return;
            struck.push_back(h);
            struck_people += static_cast<double>(s.cell_population[h]);
        });
        const double defence = owner != 0 ? power[owner] * control_of(owner, target) : struck_people * kLevy;
        const double attack = power[id] * control_of(id, target);
        if (attack <= 0.0 || rng.uniform() >= attack / (attack + defence)) continue;
        ++s.raids;
        s.events.push_back({tick, EventType::Raid, target, static_cast<std::int64_t>(id)});
        for (CellId h : struck) {
            s.strife[h] = 3;
            s.last_raid[h] = tick;
            kill(s, h, kRaidDeaths, false, rng);
            // Captives carried off to the raiders' camp.
            take_captives(s, h, p.capital, captive_share(w, s, id, h, BondageSystem::kRaidCaptives), rng, arrivals);
        }
        if (owner != 0) s.polities[owner].shock += kShockRaid;
        // The raiders drive off herds and carry off grain.
        if (s.env.food_store.size() == n) {
            for (CellId h : struck) {
                const double q = kRaidLoot * s.env.food_store[h];
                s.env.food_store[h] -= q;
                s.env.food_store[p.capital] += q;
            }
        }
        if (have_stocks) {
            for (CellId h : struck) {
                for (std::size_t g = 0; g < ng; ++g) {
                    if (g == content.food_good) continue;
                    const double q = kRaidLoot * s.stocks[h * ng + g];
                    s.stocks[h * ng + g] -= q;
                    s.stocks[p.capital * ng + g] += q;
                    s.polities[id].plunder += q * content.goods[g].base_price;
                }
            }
        }
        // The victim's ruler buys peace with tribute, if the raiders' hold on it
        // would be firm enough that it could not soon stop paying, and it has
        // not just stopped paying them (that is for a war to settle).
        if (owner != 0 && s.polities[owner].bond == Bond::None && power[id] > kRaidTributeRatio * power[owner] &&
            armies.strength[owner] < Diplomacy::kWithholdRatio * hold_over(id, owner) && !tribute_withheld(s, id, owner) &&
            war_between(s, id, owner) == 0 && rng.uniform() < kRaidTribute) {
            subjugate(s, owner, id, herder_tribe(w, s, owner) ? Bond::Vassal : Bond::Tributary, tick);
            allies.build(s, np);  // the new subject's alliances ended
        }
    }

    // ---- Refugees arrive; the dead are gone.
    s.cohorts.insert(s.cohorts.end(), arrivals.begin(), arrivals.end());
    s.normalize_cohorts(n);

    // ---- Polities overrun this year, left with no land, end now.
    std::vector<std::uint8_t> landed(s.polities.size(), 0);
    for (CellId c = 0; c < n; ++c) landed[s.polity_of[c]] = 1;
    for (std::uint32_t id = 1; id < s.polities.size(); ++id) {
        Polity& p = s.polities[id];
        if (p.ended != kNever || landed[id]) continue;
        p.ended = tick;
        if (p.fate == PolityFate::Living) p.fate = PolityFate::Conquered;
        s.events.push_back({tick, EventType::PolityEnded, p.capital, static_cast<std::int64_t>(id)});
        // Its subjects go free and its alliances end with it.
        for (Polity& q : s.polities) {
            if (q.overlord == id) {
                q.overlord = 0;
                q.bond = Bond::None;
            }
        }
        for (Alliance& a : s.alliances) {
            if (a.ended == kNever && (a.a == id || a.b == id)) a.ended = tick;
        }
    }
}

std::int64_t kill_in_strife(SimState& s, CellId c, double share, RngStream& rng) { return kill(s, c, share, false, rng); }

}  // namespace histsim
