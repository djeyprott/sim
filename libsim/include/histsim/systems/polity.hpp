// Towns, cities and polities (M3).
//
// Towns grow where farming feeds many people per km^2 (a surplus that can
// feed people who do not farm), more at the seats of rulers. Once a cell's
// towns hold 5,000 people it has a city, named in its people's language.
// Towns are deadlier (crowding and dirt: the urban graveyard effect) and
// raise disease contact, so crowd diseases can finally keep circulating.
//
// Polities form where dense farming, a taste for hierarchy and circumscription
// (people cannot easily leave: fertile land hemmed in by sea, desert or
// mountains, after Carneiro 1970) come together. A polity's control of a cell
// fades with distance from its capital: control = 1 / (1 + (d / reach)^2),
// with reach growing with administrative techniques (writing, bureaucracy,
// roads) and contact (horses, wheels, sails). So a chiefdom without writing
// holds about one cell, a state with writing a ring around its capital, and
// only states with bureaucracy and roads reach further. Polities absorb
// weakly held stateless neighbours, lose provinces they barely control, and
// now and then split in civil war; land changes hands between polities only
// in war (war.hpp).
//
// Polities do not fall by a set chance: each has a stability that tracks its
// resilience (a taste for hierarchy and ritual, writing, bureaucracy) against
// what weighs on it now: famine, the toll of war, overreach, poverty,
// epidemics and subjects of other cultures. Fragile polities lose provinces,
// fall into civil war and break up, and the cause is recorded. A chiefdom
// breaks into its villages; a state leaves a core under its capital and
// successor states around its other towns. Only succession disputes, until
// rulers are simulated, remain a small chance.
#pragma once

#include <array>
#include <string>
#include <vector>

#include "histsim/scheduler.hpp"

namespace histsim {

class SettlementSystem final : public System {
public:
    [[nodiscard]] std::string_view name() const noexcept override { return "settlement"; }
    [[nodiscard]] Phase phase() const noexcept override { return Phase::Production; }
    [[nodiscard]] Tick period() const noexcept override { return kTicksPerYear; }
    void step(StepContext& ctx) override;

    // Town share target = kPerSurplus x (people fed by farmland per km^2 -
    // kThreshold), up to kMax; a realm's seat (its capital's hinterland, as
    // far as it holds it: the capital cell at level 5) gets kCapital more.
    static constexpr double kThreshold = 0.4;
    static constexpr double kPerSurplus = 0.08;
    static constexpr double kMax = 0.35;
    static constexpr double kCapital = 0.04;
    static constexpr double kRate = 0.01;  // share of the gap closed per year
    static constexpr double kCityPeople = 5000.0;
};

// Rulers and dynasties. Each polity has a ruler, of a house (dynasty). A
// new polity's first ruler founds a house; each year a ruler may die (the
// forager life table x kRulerMortality, by age), and an heir of the house
// succeeds: a child (under kAdultAge, ruled for by a regent) if the ruler
// died young. A succession is disputed with chance kDispute x (1.5 -
// stability) x 2 for a child heir: then the realm may break up
// (kBreakupChiefdom, or kBreakupState with writing, out of the disputed),
// or another house seizes the throne (a usurpation). Rulers are more or
// less able (stability target + kAbilityWeight x (ability - 0.5) x 2;
// kRegencyPenalty under a regent) and martial (war declared x (0.5 +
// martial)).
class RulerSystem final : public System {
public:
    [[nodiscard]] std::string_view name() const noexcept override { return "rulers"; }
    [[nodiscard]] Phase phase() const noexcept override { return Phase::Polities; }
    [[nodiscard]] Tick period() const noexcept override { return kTicksPerYear; }
    void step(StepContext& ctx) override;

    static constexpr double kRulerMortality = 0.8;
    static constexpr int kAdultAge = 16;
    static constexpr double kDispute = 0.15;
    // Tuned so that, with reigns of about 20-25 years, break-ups come about
    // as often as the old yearly succession-crisis chances (0.05% a year for
    // chiefdoms, 0.02% for states).
    static constexpr double kBreakupChiefdom = 0.065;
    static constexpr double kBreakupState = 0.026;
    static constexpr double kAbilityWeight = 0.1;
    static constexpr double kRegencyPenalty = 0.1;
};

// Institutions (Polity::institutions). Each year a polity without one may
// found it (kFound a year) when it qualifies:
//   temple priesthood: its rulers hold an organized faith, or ritual at the
//     capital is at least kTempleRitual with a town of kTempleTown;
//   council of notables: at least kCouncilCells cells and hierarchy at
//     least kCouncilHierarchy;
//   law code: writing;
//   standing army: writing, at least kArmyPeople people, and bronze or
//     riding.
// Effects: stability target + kTempleStability (temple), + kLawStability
// (law code); disputed successions x kTempleDispute (temple) x
// kCouncilDispute (council); division pressure x kLawDivision; overreach x
// kArmyOverreach and war strength x kArmyStrength (army). Below kFragile
// stability each may be lost (kDecay a year). A state's core and successors
// inherit its institutions, but not its army.
struct Institutions {
    static constexpr double kFound = 0.01;
    static constexpr double kDecay = 0.01;
    static constexpr double kTempleRitual = 0.6;
    static constexpr double kTempleTown = 5000.0;
    static constexpr std::size_t kCouncilCells = 3;
    static constexpr double kCouncilHierarchy = 0.4;
    static constexpr double kArmyPeople = 300000.0;
    static constexpr double kTempleStability = 0.05;
    static constexpr double kLawStability = 0.05;
    static constexpr double kTempleDispute = 0.8;
    static constexpr double kCouncilDispute = 0.6;
    static constexpr double kLawDivision = 0.7;
    static constexpr double kArmyOverreach = 0.7;
    static constexpr double kArmyStrength = 1.25;
};

// Laws (Polity::laws): what the crown may do, each 0 (most central) to 2.
//   tenure: governors appointed and rotated every kTermYears (0; needs
//     writing), for life (1), or hereditary (2: an heir keeps the office,
//     its years and its power base);
//   taxes: the crown collects (0; needs scribes: x kDirectTax of the grain,
//     and governors hold back at most kHoldCap[0]), governors collect and
//     remit (1), or governors keep their provinces' grain (2);
//   army: a royal army (0; needs a standing army) raises the provinces'
//     soldiers whatever their governors hold back; governors' levies (1);
//     governors' private armies (2: the crown gets kPrivateLevy);
//   succession: an heir (0), elective (1; needs a council: disputes x
//     kElectiveDispute, no child is chosen), or partible (2: at a ruler's
//     death a realm with provinces is shared out among the sons with chance
//     kPartition, the far half going to a younger son).
// Loyalty target + kAppointedLoyalty with appointed governors and
// - kHereditaryLoyalty with hereditary ones.
// Governors hold back: each year a governor's share held back moves
// kHoldRate of the way to clamp(ambition - loyalty, 0, kHoldCap[taxes]);
// the grain held back feeds his seat (economy.cpp), the soldiers stay home
// (war.cpp).
// The tug of war, once a year in a realm with provinces:
//   reform: a crown at least kReformStability stable, at peace, under an
//     adult ruler moves one law a step toward the centre (taxes, army,
//     tenure, succession, the first that can move) with chance kReform x
//     ability x stability; every province loses kReformLoyalty;
//   concession: a weak crown (a child ruler, a war going badly, or
//     stability below kWeakStability) moves one law a step outward
//     (tenure, taxes, army, succession) with chance kConcede x weakness;
//     every province gains kConcessionLoyalty;
//   pacts: the governors below kPactLoyalty loyalty with at least
//     kPactAmbition ambition band together. If at least two, and their
//     provinces' people x (0.5 + held back) are at least kPactRatio of the
//     rest of the realm's, they press the crown (kPactAct a year): a crown
//     no stronger than they, or one that yields (kYield), concedes a law
//     and their loyalty rises by kConcessionLoyalty; otherwise they rise
//     together as one realm under the most ambitious of them, at war for
//     independence.
// A law whose prerequisite is lost (writing, scribes, the army, the
// council) falls back a step.
struct Laws {
    enum Law : std::uint8_t { Tenure = 0, Taxes = 1, Army = 2, Succession = 3 };
    static constexpr std::int64_t kTermYears = 10;
    static constexpr double kAppointedLoyalty = 0.05;
    static constexpr double kHereditaryLoyalty = 0.1;
    static constexpr double kDirectTax = 1.3;
    static constexpr std::array<double, 3> kHoldCap{0.1, 0.5, 1.0};
    static constexpr double kHoldRate = 0.1;
    static constexpr double kPrivateLevy = 0.4;
    static constexpr double kElectiveDispute = 0.5;
    static constexpr double kPartition = 0.5;
    static constexpr double kReformStability = 0.6;
    static constexpr double kReform = 0.03;
    static constexpr double kReformLoyalty = 0.1;
    static constexpr double kWeakStability = 0.4;
    static constexpr double kConcede = 0.05;
    static constexpr double kConcessionLoyalty = 0.15;
    static constexpr double kPactLoyalty = 0.5;
    static constexpr double kPactAmbition = 0.5;
    static constexpr double kPactRatio = 0.5;
    static constexpr double kPactAct = 0.1;
    static constexpr double kYield = 0.5;
};

// Authority (Polity::authority): the crown's standing. It falls by
// kAuthorityProvince for each province or faction that breaks away, by
// kAuthorityDefeat x the war score for a war its realm leads and loses (and
// kAuthorityCapital more if its capital fell), and by kAuthoritySubject for
// each subject that goes free; it grows by kAuthorityVictory for a war won,
// and recovers kAuthorityRecover x (0.5 + the ruler's ability) a year. A
// crown low in authority is weaker in every way: each province's loyalty
// target - kAuthorityLoyalty x (1 - authority); its levies x
// (kAuthorityLevy + (1 - kAuthorityLevy) x authority); its hold on subjects
// x (0.5 + 0.5 x authority). So losses compound.
struct Authority {
    static constexpr double kAuthorityProvince = 0.12;
    static constexpr double kAuthorityDefeat = 0.2;
    static constexpr double kAuthorityCapital = 0.2;
    static constexpr double kAuthoritySubject = 0.05;
    static constexpr double kAuthorityVictory = 0.05;
    static constexpr double kAuthorityRecover = 0.01;
    static constexpr double kAuthorityLoyalty = 0.4;
    static constexpr double kAuthorityLevy = 0.5;
};
void lose_authority(SimState& state, std::uint32_t polity, double by);

// Governors' politics (SimState::governor_ties). Each pair of governors in
// a realm has an opinion of each other that moves kTieRate of the way to a
// target: + kTieNear if their seats are within kTieNearKm, + kTieKin if their
// seats' peoples share a culture root, + kTieCause if both are disloyal
// (below Laws::kPactLoyalty), - kTieRivals if both are ambitious (at least
// kTieAmbition). A new governor starts at the target.
//   Pacts are made among friends: a disloyal, ambitious governor (Laws) and
//   the governors who think well of him (at least kPactTie) and waver
//   (loyalty below kWaver), and their friends in turn.
//   Rivals (opinion below kRivalTie) intrigue: the more ambitious denounces
//   the other at court (kDenounce x ambition a year); a crown at least
//   kDenounceStability stable whose governors are not hereditary removes
//   the accused, whose province loses kDenounceLoyalty, unless he is
//   ambitious and disloyal (above PolitySystem::kDefiant, below kStayLoyal)
//   and breaks away instead.
//   Foreign courting: a governor whose seat lies within kCourtKm of the
//   capital of a realm that thinks ill of his crown (below kCourtOpinion) is
//   courted by it: his province's loyalty target - kCourted x ambition.
struct GovernorPolitics {
    static constexpr double kTieRate = 0.1;
    static constexpr double kTieNear = 0.15;
    static constexpr double kTieNearKm = 1200.0;
    static constexpr double kTieKin = 0.15;
    static constexpr double kTieCause = 0.35;
    static constexpr double kTieRivals = 0.6;
    static constexpr double kTieAmbition = 0.6;
    static constexpr double kPactTie = 0.3;
    static constexpr double kWaver = 0.65;
    static constexpr double kRivalTie = -0.2;
    static constexpr double kDenounce = 0.05;
    static constexpr double kDenounceStability = 0.4;
    static constexpr double kDenounceLoyalty = 0.1;
    static constexpr double kCourtKm = 1500.0;
    static constexpr double kCourtOpinion = -0.3;
    static constexpr double kCourted = 0.2;
};

// "governors appointed" etc.: a law's level in words.
const char* law_name(Laws::Law law);
const char* law_level_name(Laws::Law law, std::uint8_t level);
const char* institution_name(Institution i);

// A ruler's name with regnal number ("Kimo II"), and his or her age now.
std::string ruler_name(const Ruler& ruler);
int ruler_age(const Ruler& ruler, Tick now);

class PolitySystem final : public System {
public:
    [[nodiscard]] std::string_view name() const noexcept override { return "polities"; }
    [[nodiscard]] Phase phase() const noexcept override { return Phase::Polities; }
    [[nodiscard]] Tick period() const noexcept override { return kTicksPerYear; }
    void step(StepContext& ctx) override;

    // Each year the rulers' people (the capital's speakers of the polity's
    // language) send kOfficials x control x the people of each province held
    // at least kMinControl: officials, garrisons and merchants, who carry
    // the rulers' language (and, with its prestige, spread it).
    static constexpr double kOfficials = 0.001;
    // The capital moves to a town of the realm (for nomads, any cell) with
    // this many times as many townspeople (people) as the old seat.
    static constexpr double kCapitalMove = 2.0;
    // Reach of a capital's rule without administrative techniques.
    static constexpr double kBaseReachKm = 85.0;
    // Below this control a polity cannot take a cell; below kSecedeBelow a
    // province may break away (kSecession a year).
    static constexpr double kMinControl = 0.3;
    static constexpr double kSecedeBelow = 0.2;
    static constexpr double kSecession = 0.01;
    // Formation, checked every kFormationYears: farming share, people per
    // km^2 and hierarchy needed, and the base chance per check.
    static constexpr std::int64_t kFormationYears = 5;
    static constexpr double kMinFarming = 0.5;
    static constexpr double kMinDensity = 0.4;
    static constexpr double kMinHierarchy = 0.3;
    static constexpr double kFormation = 0.01;
    // Expansion: chance a year of taking the best stateless neighbour.
    static constexpr double kAnnex = 0.03;
    // Worth: a settled realm (its capital not living mostly by herds) takes
    // only land worth ruling: where crops (farming x (1 - herding)) are at
    // least kWorthCrops of the food, or trade passing through is worth at
    // least kTradePerPerson a head. Herders' and foragers' land it leaves
    // alone: little to tax, and people who can move away from tax
    // collectors. Herding realms and nomads take pasture as before.
    static constexpr double kWorthCrops = 0.25;
    // Direct rule only as far as the realm can manage it. Capacity: ruling a cell directly takes 1 / control of the realm's
    // administration (a level-5 cell's worth of land); a realm runs at most
    // kAdminLoad x (1 + administration) x (1 + 0.3 contact) (x kNomadReach
    // for nomads). At capacity it takes no more land, and it makes war on a
    // neighbour for tribute rather than for its land.
    static constexpr double kAdminLoad = 40.0;
    // A settled realm at kTributeLoad of its capacity makes war for tribute:
    // its victories in the field win it a tributary, not land.
    static constexpr double kTributeLoad = 0.8;
    // Civil war: chance a year per unit of (1 - mean control), for polities
    // of at least kCivilWarCells cells.
    static constexpr double kCivilWar = 0.004;
    static constexpr std::size_t kCivilWarCells = 6;
    // Stability. Each year it moves toward a target (by kStabilityRise of
    // the gap when rising, kStabilityFall when falling):
    //   target = kStabilityBase + resilience - sum of weight x pressure
    //   resilience = kHierarchyWeight x hierarchy + kRitualWeight x ritual
    //                (of the people at the capital) + kWritingWeight with
    //                writing + kBureaucracyWeight with bureaucracy +
    //                kFaithWeight x share of people holding the rulers'
    //                organized faith (or a sect of it)
    // Pressures (0-1): famine = kFamineScale x share of people beyond
    // capacity; war = shock; overreach = 1 - people-weighted mean control,
    // where control counts kMobileRule x mobility less (mobile people slip
    // away from tax collectors and garrisons);
    // poverty = 1 - (trade value per person / kTradePerPerson); epidemic =
    // kEpidemicScale x (disease deaths per person - kUsualDiseaseDeaths);
    // division = share of people whose culture is of another lineage +
    // kFaithDivision x share holding an organized faith not the rulers' +
    // kBondDivision x share held in bondage.
    static constexpr double kStabilityBase = 0.45;
    static constexpr double kStabilityRise = 0.1;
    static constexpr double kStabilityFall = 0.3;
    static constexpr double kHierarchyWeight = 0.25;
    static constexpr double kRitualWeight = 0.15;
    static constexpr double kWritingWeight = 0.1;
    static constexpr double kBureaucracyWeight = 0.1;
    static constexpr double kFaithWeight = 0.1;
    static constexpr double kMobileRule = 0.5;
    static constexpr double kBondDivision = 0.5;
    static constexpr double kFaithDivision = 0.5;
    static constexpr std::array<double, kPressureCount> kPressureWeight = {1.0, 0.8, 0.5, 0.15, 0.6, 0.3};
    static constexpr double kFamineScale = 3.0;
    static constexpr double kTradePerPerson = 0.05;
    static constexpr double kEpidemicScale = 40.0;
    static constexpr double kUsualDiseaseDeaths = 0.005;
    static constexpr double kShockDecay = 0.2;  // share of the war shock that fades a year
    // A people on the march, and for kArrivalYears after it settles, holds
    // together under its war leaders (+kMarchCohesion to the target) and
    // lives off the herds and stores it brings and the harvests it takes
    // (famine pressure x kMarchFamine).
    static constexpr std::int64_t kArrivalYears = 20;
    static constexpr double kMarchCohesion = 0.15;
    static constexpr double kMarchFamine = 0.3;
    // A polity below kFragile stability breaks up with chance kCollapse x
    // ((kFragile - stability) / kFragile)^2 a year. Fragility also speeds
    // secession and civil war (x 2 x (1 - stability)).
    static constexpr double kFragile = 0.3;
    static constexpr double kCollapse = 0.3;
    // Succession disputes: until rulers are simulated (M3 part 6), a small
    // chance a year that a ruler's death splits the polity whatever its
    // state, larger for chiefdoms (rule by kin) than for states.
    static constexpr double kChiefdomSuccession = 0.0005;
    static constexpr double kStateSuccession = 0.0002;
    // When a state breaks up, its core (cells it controls at least kCoreControl)
    // stays together under the old capital. Elsewhere, places with the
    // farming, density and hierarchy to found a polity are ranked by
    // (townspeople + kSeatRural x people) x hierarchy, x kSeatWriting if they
    // know writing and x kSeatBureaucracy with scribes; strongest first, each
    // not already held (control at least kMinControl) by a stronger seat
    // becomes the seat of a successor that takes the cells it holds best, as
    // far as its own administration reaches (a province at least, in a state). Seats with writing are successor
    // states, the others chiefdoms; cells no seat holds fall back to
    // villages. A chiefdom of at least kSplitChiefdomCells (level-5) cells
    // breaks the same way into smaller chiefdoms; a smaller one dissolves.
    static constexpr double kCoreControl = 0.5;
    static constexpr double kSeatRural = 0.05;
    static constexpr double kSeatWriting = 4.0;
    static constexpr double kSeatBureaucracy = 2.0;
    static constexpr std::size_t kSplitChiefdomCells = 3;
    // A seat in a fallen state reaches at least kProvinceReachKm: it held a
    // province.
    static constexpr double kProvinceReachKm = 200.0;
    // Provinces. A state (a polity with writing) of at least
    // kProvinceMinCells (level-5) cells is divided into provinces seated at its largest towns at least
    // kProvinceSpacingKm from the capital and from each other (ranked by
    // townspeople + kSeatRural x people); each cell belongs to the nearest
    // seat, the capital's being the crown's own. Each province has a governor
    // (a figure); its loyalty moves kLoyaltyRate of the way a year toward
    //   kLoyaltyBase + kLoyaltyStability x stability + kLoyaltyControl x
    //   control at its seat + kLoyaltyPeople (its people are the rulers')
    //   + kLoyaltyFaith (and their faith) + kLoyaltyAmbition x (0.5 -
    //   governor's ambition) + kLoyaltyAbility x (the ruler's ability - 0.5)
    //   - kLoyaltyDefeat x how badly a war the crown leads is going (its war
    //   score against it) - kLoyaltyTenure x min(1, years in office /
    //   kTenureYears) (a governor long in office makes the province his own).
    // A new ruler costs every province kNewReignLoyalty at once.
    // A province below kAutonomyBelow goes its own way in all but name: it
    // sends the crown only kAutonomousLevy of its soldiers. (A crown at least
    // kRecallStability stable and at peace may recall the governor of such a
    // province, kRecall a year, unless an ambitious one, above kDefiant,
    // refuses and breaks away; kRecall is 0: recalls kept empires too large.)
    // Below kRevoltBelow, it breaks away with chance kRevolt x (kRevoltBelow -
    // loyalty) / kRevoltBelow x (0.5 + ambition) a year, the governor
    // founding a house, and fights for independence; the realm loses
    // kRevoltShock stability and every other province kRevoltContagion
    // loyalty. When a provincial realm breaks up, provinces below
    // kStayLoyal go their own ways with their governors; the rest stay with
    // the rump. Provincial realms lose land this way instead of by cell
    // secession and civil war.
    static constexpr std::size_t kProvinceMinCells = 4;
    static constexpr double kProvinceSpacingKm = 500.0;
    static constexpr double kLoyaltyRate = 0.1;
    static constexpr double kLoyaltyBase = 0.0;
    static constexpr double kLoyaltyStability = 0.5;
    static constexpr double kLoyaltyControl = 0.4;
    static constexpr double kLoyaltyPeople = 0.1;
    static constexpr double kLoyaltyFaith = 0.05;
    static constexpr double kLoyaltyAmbition = 0.3;
    static constexpr double kRevoltBelow = 0.4;
    static constexpr double kRevolt = 0.05;
    static constexpr double kRevoltShock = 0.05;
    static constexpr double kRevoltContagion = 0.05;
    static constexpr double kStayLoyal = 0.6;
    static constexpr double kLoyaltyAbility = 0.3;
    static constexpr double kLoyaltyDefeat = 0.3;
    static constexpr double kLoyaltyTenure = 0.15;
    static constexpr double kTenureYears = 30.0;
    static constexpr double kNewReignLoyalty = 0.1;
    static constexpr double kAutonomyBelow = 0.45;
    static constexpr double kAutonomousLevy = 0.3;
    static constexpr double kRecallStability = 0.6;
    static constexpr double kRecall = 0.0;
    static constexpr double kDefiant = 0.7;
    // When a state breaks up, its heir at the old capital keeps the core (or,
    // with provinces, the loyal ones) with chance kHeirHolds (always after a
    // disputed succession: a claimant holds the capital); otherwise the old
    // capital is one claimant among the rest, with its own reach.
    static constexpr double kHeirHolds = 0.5;
    // Civil war: a free realm with provinces, or of at least
    // kCivilWarMinCells (level-5) cells, that a crisis (not a disputed
    // succession) would break up splits into factions instead. The crown
    // keeps the land it holds firmly (control at least kCivilCore; after
    // an epidemic, which thins its army, at least kEpidemicCore). Up to
    // kMaxFactions rise against it: in a realm with provinces, its disloyal
    // provinces (below kStayLoyal) by people x (0.5 + held back), under
    // their governors; otherwise the most populous outlying towns at least
    // kFactionSpacingKm apart, under claimants (after a famine the first of
    // them a rebel), each reaching at least a province's reach. The rest of
    // the land goes to the nearest faction within reach, else falls away to
    // local strongmen. Each faction fights the crown for the
    // throne (WarGoal::Succession): the victor rules the whole realm. The
    // factions are rival claimants to each other (diplomacy.hpp). The crown
    // is left at kCivilWarStability. A civil war ends when one side alone is
    // left of them (reunified) or every war among them is over with two or
    // more left (divided).
    static constexpr std::size_t kCivilWarMinCells = 6;
    static constexpr std::size_t kMaxFactions = 3;
    static constexpr double kCivilCore = 0.7;
    static constexpr double kEpidemicCore = 0.85;
    static constexpr double kFactionSpacingKm = 300.0;
    static constexpr double kCivilWarStability = 0.3;
    // In a break-up (where no heir keeps the capital), each would-be seat's
    // score is x kFallenCapital at the old capital (the fallen court is
    // discredited, its city sacked or deserted) and x a random factor
    // between kSeatLuckMin and 2 - kSeatLuckMin (its local strongmen), so
    // the old capital no longer always chooses first.
    static constexpr double kFallenCapital = 0.6;
    static constexpr double kSeatLuckMin = 0.4;
    // A disputed succession in a free realm of at least kPretenderMinCells
    // (level-5) cells is fought out instead of breaking it up: the
    // claimant's party takes the provinces below kStayLoyal (at least the
    // least loyal one; without provinces, the half of the realm farthest from
    // the capital) and fights a war of succession (WarGoal::Succession). The
    // victor rules the whole realm (a claimant from the old capital); a war
    // that ends in neither's favour leaves the realm divided, the two rival
    // heirs (diplomacy.hpp) with cause for war on each other.
    static constexpr std::size_t kPretenderMinCells = 2;
    // Peasant uprisings, in states. Each province, and the crown's own land,
    // has an unrest that moves kUnrestRate of the way a year toward
    //   kUnrestHunger x (share of its people beyond what its land feeds) +
    //   kUnrestCrowding x (people / what the land feeds - kCrowdedFrom) /
    //   kCrowdedSpan (0-1: land hunger, as the land fills up) +
    //   kUnrestAtWar (at war) + kUnrestWar x the recent toll of war (shock) +
    //   kUnrestPlague x epidemic pressure +
    //   kUnrestTribute (tribute paid to an overlord) + kUnrestForeign
    //   (rulers of another people) + kUnrestFaith (and faith) +
    //   kUnrestInept x (0.5 - its governor's, or on the crown's land the
    //   ruler's, ability).
    // Above kRiseAbove, the people rise with chance kRise x (unrest -
    // kRiseAbove) / (1 - kRiseAbove) a year, kRebelShare x unrest of them
    // taking up arms against a force of kGarrison x the realm's strength x
    // the control at the seat x (0.5 + stability) (x kArmyGarrison with a
    // standing army). Crushed (chance force / (force + rebels)), kCrushDeaths
    // of the region's people die, unrest falls by kCrushCalm and the realm
    // loses kUprisingShock stability. Victorious, kRebelDeaths die; a
    // province breaks away under the rebel leader, and on the crown's land,
    // or with kOverthrowRatio times the force, the dynasty falls and the
    // leader takes the throne; the realm loses kUprisingWinShock stability.
    static constexpr double kUnrestRate = 0.2;
    static constexpr double kUnrestHunger = 1.0;
    static constexpr double kUnrestWar = 0.3;
    static constexpr double kUnrestCrowding = 0.3;
    static constexpr double kCrowdedFrom = 0.85;
    static constexpr double kCrowdedSpan = 0.3;
    static constexpr double kUnrestAtWar = 0.1;
    static constexpr double kUnrestPlague = 0.3;
    static constexpr double kUnrestTribute = 0.15;
    static constexpr double kUnrestForeign = 0.15;
    static constexpr double kUnrestFaith = 0.1;
    static constexpr double kUnrestInept = 0.2;
    static constexpr double kRiseAbove = 0.3;
    static constexpr double kRise = 0.08;
    static constexpr double kRebelShare = 0.15;
    static constexpr double kGarrison = 0.1;
    static constexpr double kArmyGarrison = 1.5;
    static constexpr double kCrushDeaths = 0.02;
    static constexpr double kCrushCalm = 0.5;
    static constexpr double kUprisingShock = 0.03;
    static constexpr double kRebelDeaths = 0.01;
    static constexpr double kOverthrowRatio = 2.0;
    static constexpr double kUprisingWinShock = 0.1;
    // Generals. A state at war or with a standing army has a general (a
    // figure); his side fights at (1 - kGeneralSkill / 2 + kGeneralSkill x
    // martial) of its strength. A victory brings kFameVictory fame
    // (kFameCapital more if the enemy capital fell), a defeat costs
    // kFameDefeat and with chance kDismiss his command; fame fades kFameFade
    // a year. Each year he may seize the throne with chance kCoup x fame x
    // (0.5 + ambition) x (1.5 - stability) x (1.5 - the ruler's ability), x 2
    // under a regency. A general of at least kUsurperFame is the usurper when
    // a disputed succession goes to another house.
    static constexpr double kGeneralSkill = 0.5;
    static constexpr double kFameVictory = 0.3;
    static constexpr double kFameCapital = 0.3;
    static constexpr double kFameDefeat = 0.3;
    static constexpr double kDismiss = 0.5;
    static constexpr double kFameFade = 0.03;
    static constexpr double kCoup = 0.01;
    static constexpr double kUsurperFame = 0.3;
    // High priests. A state with a temple priesthood or an organized faith
    // has a high priest (a figure): he lends a pious ruler legitimacy and
    // turns on an impious one, the stability target moving by
    // kPriestLegitimacy x 2 x (the ruler's piety - 0.5) x (0.5 + his piety);
    // a zealous one (piety above 0.5) stirs the people of other faiths,
    // unrest + kPriestZeal x 2 x (piety - 0.5).
    static constexpr double kPriestLegitimacy = 0.1;
    static constexpr double kPriestZeal = 0.1;
    // A general at the head of a field army that has won battles is that
    // much more dangerous: coup chance x (1 + kArmyCoup x min(2, its victories)).
    static constexpr double kArmyCoup = 1.0;
    static constexpr double kSuccessorStability = 0.5;
    // Nomad confederations form on open pasture (pasture quality at least
    // kNomadPasture: grassland, shrubland, savanna) where herds give at least
    // kNomadPastoral of the farm food, people ride (horses, or camels in deserts) and warfare is at
    // least kNomadWarfare: chance kNomadFormation x warfare x (1 + wealth of
    // the farmers within raiding range / kShadowWealth, at most kShadowMax)
    // per check, but only with a state (a polity with writing) within
    // kShadowKm (otherwise kNoShadow times as readily): the shadow empire
    // (Barfield 1989), steppe confederations living off the tribute and
    // trade of agrarian neighbours. Mounted herders who do not band
    // together form tribal chiefdoms. Their rule reaches kNomadReach
    // times as far. Conquest
    // dynasties stop being nomads kSettleYears after taking a state.
    // Herders without mounts form ordinary (tribal) chiefdoms, needing only
    // kHerderDensity x kMinDensity people per km^2; those that later take
    // to riding in mounted country become confederations. Camel keepers who
    // ride count desert and dry scrub as mounted country too.
    static constexpr double kHerderDensity = 0.25;
    static constexpr double kNomadPasture = 1.0;
    static constexpr double kNomadPastoral = 0.5;
    static constexpr double kNomadWarfare = 0.4;
    static constexpr double kNomadFormation = 0.01;
    static constexpr double kShadowWealth = 20000.0;
    static constexpr double kShadowMax = 5.0;
    static constexpr double kNomadReach = 2.0;
    // ... once they have bronze arms (mounted warfare as the steppe knew it,
    // got by contact with the states); before, kNomadReachEarly.
    static constexpr double kNomadReachEarly = 1.3;
    // A confederation needs a state within this distance (the shadow empire).
    static constexpr double kShadowKm = 1500.0;
    // Without one, confederations still form, kNoShadow times as readily:
    // the steppe's own wars could unite it too (the early Scythians).
    static constexpr double kNoShadow = 0.2;
    // A riding herder chiefdom becomes a confederation with chance
    // kRiderUnite a check beside a state (x kNoShadow without): most riding
    // tribes stay tribes, for a confederation to take in as clans.
    static constexpr double kRiderUnite = 0.05;
    static constexpr std::int64_t kSettleYears = 60;
};

// Towns raise mortality (x (1 + kUrbanMortality x urban share)) and disease
// contact (density x (1 + kUrbanCrowding x urban share)).
inline constexpr double kUrbanMortality = 0.3;
inline constexpr double kUrbanCrowding = 20.0;

// People and townspeople of each cell's hinterland (World::for_hinterland),
// so thresholds like "a town of 20,000" mean the same at every grid level. At
// grid level 5 and coarser, a cell's own.
void hinterland_people(const World& world, const SimState& state, std::vector<double>& people,
                       std::vector<double>& town);

// How far a capital's rule reaches, in km, from the techniques known there.
double polity_reach_km(const World& world, const SimState& state, CellId capital);
// How much further a polity's rule reaches for being nomadic (1 if not):
// kNomadReach with bronze arms, kNomadReachEarly without.
[[nodiscard]] double nomad_reach_factor(const World& world, const SimState& state, std::uint32_t polity);
// The same for a polity: nomads reach further (nomad_reach_factor).
double polity_reach(const World& world, const SimState& state, std::uint32_t polity);

// How far a realm's rule must travel: km over open level ground; dearer
// through forest, desert, tundra, rainforest and high ground (rule_terrain)
// and up steep slopes, cheaper along rivers and, for peoples with boats,
// across the sea; eased by carts, roads and ships (at half the effect they
// have on reach). Control falls with this
// distance rather than a straight line, so borders follow mountains,
// deserts, rivers and coasts.
struct RuleTravel {
    static constexpr double kRiver = 0.8;      // x km along a navigable river (/ (1 + water transport))
    static constexpr double kSea = 1.0;        // x km by sea (with boats; / (1 + water transport))
    static constexpr double kClimb = 0.6;      // overland x (1 + kClimb x height difference in km)
    static constexpr double kHighM = 1000.0;    // ground above this is rough:
    static constexpr double kHighScale = 1500.0;  // x (1 + metres above kHighM / kHighScale)
    static constexpr double kSearch = 6.0;     // each realm's distances are found out to kSearch x its reach;
    static constexpr double kFar = 1.0;        // beyond, kFar x the straight-line distance (at least the limit)
};
// How hard a cell is to cross: 1 for temperate lowland, 0.9 open
// grassland, 1.4 boreal forest, 2 desert, tundra and rainforest, 4 ice;
// more high up.
[[nodiscard]] double rule_terrain(const World& world, CellId cell);

// Each living realm's travel distance (as above) from its capital to the
// cells within its search radius, found once per system step.
class RuleField {
public:
    void build(const World& world, const SimState& state, const std::vector<double>& reach);
    [[nodiscard]] double km(const World& world, const SimState& state, std::uint32_t polity, CellId cell) const;

private:
    std::vector<std::vector<std::pair<CellId, double>>> near_;  // per polity, sorted by cell
    std::vector<double> limit_;
};
// One realm's travel distance to one cell (a search of its own: for the
// viewer and rare uses).
[[nodiscard]] double rule_km(const World& world, const SimState& state, std::uint32_t polity, CellId cell);
// The same between any two cells, under the techniques known at `from`.
[[nodiscard]] double rule_km_between(const World& world, const SimState& state, CellId from, CellId to, double limit_km);

// How much administration a realm can run directly (see kAdminLoad), and
// each living realm's load: the sum over its cells of 1 / control (in
// level-5 cells' worth of land).
[[nodiscard]] double admin_capacity(const World& world, const SimState& state, std::uint32_t polity);
[[nodiscard]] std::vector<double> admin_loads(const World& world, const SimState& state, const RuleField& rule,
                                              const std::vector<double>& reach);

// Control a polity has over a cell at a distance from its capital (0-1).
[[nodiscard]] inline double polity_control(double distance_km, double reach_km) {
    const double r = distance_km / reach_km;
    return 1.0 / (1.0 + r * r);
}

// How a polity's general scales its strength in war (1 without one).
[[nodiscard]] inline double general_factor(const SimState& s, std::uint32_t polity) {
    if (polity == 0 || polity >= s.polities.size()) return 1.0;
    const std::uint32_t c = s.polities[polity].commander;
    if (c == 0 || c >= s.commanders.size() || s.commanders[c].figure >= s.figures.size()) return 1.0;
    return 1.0 - PolitySystem::kGeneralSkill / 2.0 + PolitySystem::kGeneralSkill * s.figures[s.commanders[c].figure].martial;
}

// "chiefdom", "state", "empire" or (nomads without writing) "confederation".
const char* polity_level(const World& world, const SimState& state, std::uint32_t polity);

// A polity's cells, people and area now.
struct PolitySize {
    std::size_t cells = 0;
    std::int64_t people = 0;
    double area_km2 = 0.0;
};
PolitySize polity_size(const World& world, const SimState& state, std::uint32_t polity);

// "famine", "war", ... for a pressure; "a succession crisis" for that cause.
const char* pressure_name(Pressure pressure);
// How a polity ended, in words: "collapsed in famine", "conquered", ...
std::string polity_fate_text(const Polity& polity);

// Whether a polity's capital knows writing (what makes it a state).
bool polity_has_writing(const World& world, const SimState& state, std::uint32_t polity);

// A ruler's means to hold people on the land or move them (rulers' policy:
// MigrationSystem, WarSystem): registers of the people are needed (writing);
// a scribal bureaucracy gives the full means, without one kPolicyNoScribes.
inline constexpr double kPolicyNoScribes = 0.5;
double policy_means(const World& world, const SimState& state, std::uint32_t polity);
// The ambition of a polity's ruler, 0-1 (0.5 without one).
double ruler_ambition(const SimState& state, std::uint32_t polity);

}  // namespace histsim
