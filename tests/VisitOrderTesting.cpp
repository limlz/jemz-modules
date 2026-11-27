#include "travel_times.h"
#include "visit_order.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iostream>
#include <limits>
#include <numeric>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

// Headless tests for the itinerary solver (SCRUM-325). Run one case by name:
// sggw_visit_order_tests <case>. Each case returns the number of failed checks, so 0 means pass.
namespace {

int check(bool Condition, const char* Message) {
	if (!Condition) {
		std::cerr << "FAIL: " << Message << std::endl;
		return 1;
	}
	return 0;
}

bool near(double First, double Second) { return std::fabs(First - Second) < 1e-9; }

const data::GeoPoint MarinaBaySands{1.2834, 103.8607};

// A point this many meters north of Marina Bay Sands (south if negative), so distances are exact.
data::GeoPoint north_of_mbs(double Meters) {
	const double MetersPerDegree = 6371000.0 * 3.14159265358979323846 / 180.0;
	return {MarinaBaySands.Latitude + Meters / MetersPerDegree, MarinaBaySands.Longitude};
}

// Small deterministic generator (no <random>, so every platform gets the same cases).
struct Lcg {
	std::uint64_t m_State;
	std::uint64_t next() { m_State = m_State * 6364136223846793005ull + 1442695040888963407ull; return m_State >> 33; }
	std::size_t below(std::size_t Limit) { return Limit ? static_cast<std::size_t>(next() % Limit) : 0; }
	double unit() { return static_cast<double>(next() % 1000001) / 1000000.0; }
};

std::vector<std::string> keys(std::size_t Count) {
	std::vector<std::string> Keys;
	for (std::size_t Index = 0; Index < Count; ++Index) Keys.push_back("s" + std::to_string(100 + Index));
	return Keys;
}

// Points in a plane, timed by straight-line distance.
sim::TravelMatrix plane(Lcg& Random, std::size_t Stops) {
	std::vector<std::pair<double, double>> Points;
	for (std::size_t Index = 0; Index <= Stops; ++Index) Points.push_back({Random.unit() * 100.0, Random.unit() * 100.0});
	sim::TravelMatrix Minutes(Points.size(), std::vector<double>(Points.size(), 0.0));
	for (std::size_t From = 0; From < Points.size(); ++From)
		for (std::size_t To = 0; To < Points.size(); ++To)
			Minutes[From][To] = std::hypot(Points[From].first - Points[To].first, Points[From].second - Points[To].second);
	return Minutes;
}

bool is_permutation_of_stops(const std::vector<std::size_t>& Order, std::size_t Stops) {
	std::vector<std::size_t> Sorted = Order, Want(Stops);
	std::sort(Sorted.begin(), Sorted.end());
	std::iota(Want.begin(), Want.end(), std::size_t{1});
	return Sorted == Want;
}

// The answer straight from the definition: try every order, in order of the stops' keys, and keep
// the first one with the least time.
std::vector<std::size_t> brute_force(const sim::TravelMatrix& Minutes, const std::vector<std::string>& Keys) {
	std::vector<std::size_t> Order(Keys.size());
	std::iota(Order.begin(), Order.end(), std::size_t{1});
	std::sort(Order.begin(), Order.end(), [&](std::size_t A, std::size_t B) { return Keys[A - 1] < Keys[B - 1]; });
	const auto rank = [&](std::size_t Stop) { return Keys[Stop - 1]; };
	std::vector<std::size_t> Best;
	double BestTime = std::numeric_limits<double>::infinity();
	do {
		const double Time = sim::order_minutes(Minutes, Order);
		// The first order always counts (infinity minus a tolerance isn't a number).
		if (Best.empty() || Time < BestTime - 1e-4) { BestTime = Time; Best = Order; }
	} while (std::next_permutation(Order.begin(), Order.end(), [&](std::size_t A, std::size_t B) { return rank(A) < rank(B); }));
	return Best;
}

// --- Cases ---

int matches_brute_force() {
	Lcg Random{325};
	const double NaN = std::numeric_limits<double>::quiet_NaN();
	int Fails = 0;
	std::size_t Cases = 0;
	for (int Round = 0; Round < 600 && Fails == 0; ++Round) {
		const std::size_t Stops = 1 + Random.below(8);
		sim::TravelMatrix Minutes = plane(Random, Stops);
		// Some cases are one-way (different times each direction), some have "no route" legs,
		// and some have many ties (small whole numbers).
		const std::size_t Kind = Random.below(4);
		for (std::size_t From = 0; From <= Stops; ++From) {
			for (std::size_t To = 0; To <= Stops; ++To) {
				if (From == To) continue;
				if (Kind == 1) Minutes[From][To] *= 0.5 + Random.unit();
				if (Kind == 2 && Random.below(6) == 0) Minutes[From][To] = Random.below(2) ? NaN : -5.0;
				if (Kind == 3) Minutes[From][To] = static_cast<double>(1 + Random.below(3));
			}
		}
		std::vector<std::string> Keys = keys(Stops);
		std::reverse(Keys.begin(), Keys.end());   // key order differs from stop numbers
		const auto Got = sim::best_visit_order(Minutes, Keys);
		const auto Want = brute_force(Minutes, Keys);
		++Cases;
		if (Got != Want) {
			std::cerr << "round " << Round << " (" << Stops << " stops, kind " << Kind << "): solver "
				<< sim::order_minutes(Minutes, Got) << " min, brute force " << sim::order_minutes(Minutes, Want) << std::endl;
			Fails += check(false, "the solver gives exactly the brute-force answer, including which of several equally quick orders");
		}
	}
	std::cout << Cases << " random cases match brute force" << std::endl;
	return Fails;
}

int large_routes_are_never_worse() {
	Lcg Random{2026};
	int Fails = 0;
	double Saved = 0.0;
	for (int Round = 0; Round < 40 && Fails == 0; ++Round) {
		const std::size_t Stops = sim::ExactStopLimit + 1 + Random.below(28);   // 13 to 40 stops: the heuristic
		const sim::TravelMatrix Minutes = plane(Random, Stops);
		const auto Keys = keys(Stops);
		const auto Order = sim::best_visit_order(Minutes, Keys);
		const double Nearest = sim::order_minutes(Minutes, sim::nearest_first_order(Minutes, Keys));
		const double Time = sim::order_minutes(Minutes, Order);
		Fails += check(is_permutation_of_stops(Order, Stops), "every stop once");
		Fails += check(Time <= Nearest + 1e-9, "never slower than nearest-first");
		Saved += 1.0 - Time / Nearest;
	}
	std::cout << "13-40 stops: on average " << 100.0 * Saved / 40.0 << "% less travel than nearest-first" << std::endl;
	return Fails;
}

int bad_tables_are_safe() {
	const double NaN = std::numeric_limits<double>::quiet_NaN();
	int Fails = 0;
	Fails += check(sim::best_visit_order({}, {}).empty(), "an empty table gives no order");
	Fails += check(sim::best_visit_order({{0.0}}, {}).empty(), "only a start gives no order");
	Fails += check(sim::best_visit_order({{0.0, 1.0}, {1.0}}, keys(1)).empty(), "a table that isn't square gives no order");
	Fails += check(sim::best_visit_order({{0.0, 1.0}, {1.0, 0.0}}, keys(2)).empty(), "keys of the wrong size give no order");
	// The direct leg to s101 has no route (NaN), so the solver goes via s100 even though that is longer.
	const sim::TravelMatrix Detour{{0.0, 5.0, NaN}, {5.0, 0.0, 1.0}, {1.0, 1.0, 0.0}};
	Fails += check(sim::best_visit_order(Detour, keys(2)) == std::vector<std::size_t>{1, 2}, "a leg with no route is avoided");
	// Every leg out of the start has no route: there is still an order, with every stop once.
	const sim::TravelMatrix Stuck{{0.0, -1.0, NaN}, {1.0, 0.0, 1.0}, {1.0, 1.0, 0.0}};
	Fails += check(is_permutation_of_stops(sim::best_visit_order(Stuck, keys(2)), 2), "with no way to avoid it, still every stop once");
	// Both orders need the no-route start leg, so both totals are about 1e9. Half a minute must still
	// count: s101 then s100 (0.5 min) beats s100 then s101 (1 min), even though s100 comes first by key.
	const sim::TravelMatrix Forced{{0.0, NaN, NaN}, {1.0, 0.0, 1.0}, {1.0, 0.5, 0.0}};
	Fails += check(sim::best_visit_order(Forced, keys(2)) == std::vector<std::size_t>{2, 1},
		"with a no-route leg in every order, the quicker order still wins by half a minute");
	return Fails;
}

int fast_enough() {
	Lcg Random{12};
	int Fails = 0;
	for (std::size_t Stops : {std::size_t{4}, sim::ExactStopLimit, std::size_t{40}}) {
		const sim::TravelMatrix Minutes = plane(Random, Stops);
		const auto Keys = keys(Stops);
		const auto Start = std::chrono::steady_clock::now();
		const auto Order = sim::best_visit_order(Minutes, Keys);
		const double Ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - Start).count();
		std::cout << Stops << " stops: " << Ms << " ms" << std::endl;
		Fails += check(is_permutation_of_stops(Order, Stops), "every stop once");
		// Far inside the 2 s on-device budget even in a Debug build; the phone is measured by the timing page.
		Fails += check(Ms < 500.0, "solving takes well under the 2 s budget");
	}
	return Fails;
}

}

int main(int argc, char** argv) {
	if (argc < 2) {
		std::cerr << "usage: sggw_visit_order_tests <case>" << std::endl;
		return 2;
	}
	struct Case { const char* m_Name; int (*m_Run)(); };
	const Case Cases[] = {
		{"matches_brute_force", matches_brute_force},
		{"large_routes_are_never_worse", large_routes_are_never_worse},
		{"bad_tables_are_safe", bad_tables_are_safe},
		{"fast_enough", fast_enough},
	};
	for (const Case& Test : Cases) {
		if (std::strcmp(argv[1], Test.m_Name) != 0) continue;
		try {
			return Test.m_Run();
		} catch (const std::exception& Error) {
			std::cerr << "FAIL: " << Test.m_Name << " threw: " << Error.what() << std::endl;
			return 1;
		}
	}
	std::cerr << "unknown case: " << argv[1] << std::endl;
	return 2;
}
