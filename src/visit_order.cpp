#include "visit_order.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numeric>

namespace sim {

namespace {

// "No route" counts as a trip this long: finite, so sums stay comparable, and far longer than any
// real day out, so such a leg is only used when every order needs one.
constexpr double NoRouteMinutes = 1e9;

double cost(const TravelMatrix& Minutes, std::size_t From, std::size_t To) {
	const double Value = Minutes[From][To];
	return std::isfinite(Value) && Value >= 0.0 ? Value : NoRouteMinutes;
}

bool valid_table(const TravelMatrix& Minutes, std::span<const std::string> Keys) {
	if (Minutes.empty() || Keys.size() + 1 != Minutes.size()) return false;
	for (const std::vector<double>& Row : Minutes) {
		if (Row.size() != Minutes.size()) return false;
	}
	return true;
}

// Stop numbers (1 to n) sorted by key, ties by number: position k in this list is the k-th stop
// by key, which is how ties between equally good orders are settled.
std::vector<std::size_t> stops_by_key(std::span<const std::string> Keys) {
	std::vector<std::size_t> Stops(Keys.size());
	std::iota(Stops.begin(), Stops.end(), std::size_t{1});
	std::stable_sort(Stops.begin(), Stops.end(),
		[&](std::size_t A, std::size_t B) { return Keys[A - 1] < Keys[B - 1]; });
	return Stops;
}

// Two route times closer than this count as the same. It's a fixed amount, not a share of the
// total: a "no route" leg makes the total about 1e9, and a share of that would be about a minute,
// enough to let a slower route through. It's still well above the rounding error of such totals.
constexpr double SameMinutes = 1e-4;

bool nearly_equal(double Value, double Target) {
	return Value <= Target + SameMinutes;
}

// Exact (Held-Karp): Remaining[mask][last] is the least time to visit every stop not in mask,
// starting from last. Then the route is rebuilt from the start, always taking the first stop by
// key that keeps the total at its best, so ties go to the order that sorts first.
std::vector<std::size_t> exact_order(const TravelMatrix& Minutes, const std::vector<std::size_t>& ByKey) {
	const std::size_t Count = ByKey.size();
	const std::uint32_t Full = (std::uint32_t{1} << Count) - 1;
	const auto c = [&](std::size_t From, std::size_t To) { return cost(Minutes, From, To); };
	std::vector<double> Remaining(static_cast<std::size_t>(Full + 1) * Count, 0.0);
	const auto at = [&](std::uint32_t Mask, std::size_t Last) -> double& { return Remaining[Mask * Count + Last]; };

	// Bigger masks first: every mask's answer uses masks with one more stop.
	for (std::uint32_t Mask = Full; Mask >= 1; --Mask) {
		for (std::size_t Last = 0; Last < Count; ++Last) {
			if (!(Mask & (std::uint32_t{1} << Last))) continue;
			if (Mask == Full) { at(Mask, Last) = 0.0; continue; }
			double Best = std::numeric_limits<double>::infinity();
			for (std::size_t Next = 0; Next < Count; ++Next) {
				const std::uint32_t Bit = std::uint32_t{1} << Next;
				if (Mask & Bit) continue;
				Best = std::min(Best, c(ByKey[Last], ByKey[Next]) + at(Mask | Bit, Next));
			}
			at(Mask, Last) = Best;
		}
		if (Mask == 1) break;   // unsigned: stop before wrapping past 0
	}

	double Target = std::numeric_limits<double>::infinity();
	for (std::size_t Next = 0; Next < Count; ++Next) Target = std::min(Target, c(0, ByKey[Next]) + at(std::uint32_t{1} << Next, Next));

	std::vector<std::size_t> Order;
	std::uint32_t Mask = 0;
	std::size_t Current = 0;    // 0 = the start; otherwise ByKey position + 1
	while (Order.size() < Count) {
		for (std::size_t Next = 0; Next < Count; ++Next) {
			const std::uint32_t Bit = std::uint32_t{1} << Next;
			if (Mask & Bit) continue;
			const std::size_t From = Current == 0 ? 0 : ByKey[Current - 1];
			const double Via = c(From, ByKey[Next]) + at(Mask | Bit, Next);
			if (!nearly_equal(Via, Target)) continue;
			Order.push_back(ByKey[Next]);
			Mask |= Bit;
			Current = Next + 1;
			Target = at(Mask, Next);
			break;
		}
	}
	return Order;
}

// Above the exact limit: start from nearest-first, then keep reversing stretches of the route while
// that makes it shorter. Each try is timed in full, so one-way travel times are handled correctly.
std::vector<std::size_t> improved_order(const TravelMatrix& Minutes, std::span<const std::string> Keys) {
	std::vector<std::size_t> Order = nearest_first_order(Minutes, Keys);
	double Total = order_minutes(Minutes, Order);
	for (int Pass = 0; Pass < 100; ++Pass) {
		bool Improved = false;
		for (std::size_t First = 0; First + 1 < Order.size(); ++First) {
			for (std::size_t Last = First + 1; Last < Order.size(); ++Last) {
				std::reverse(Order.begin() + static_cast<std::ptrdiff_t>(First), Order.begin() + static_cast<std::ptrdiff_t>(Last) + 1);
				const double Tried = order_minutes(Minutes, Order);
				if (Tried < Total - SameMinutes) {
					Total = Tried;
					Improved = true;
				} else {
					std::reverse(Order.begin() + static_cast<std::ptrdiff_t>(First), Order.begin() + static_cast<std::ptrdiff_t>(Last) + 1);
				}
			}
		}
		if (!Improved) break;
	}
	return Order;
}

}

double order_minutes(const TravelMatrix& Minutes, std::span<const std::size_t> Order) {
	double Total = 0.0;
	std::size_t From = 0;
	for (std::size_t Stop : Order) {
		Total += cost(Minutes, From, Stop);
		From = Stop;
	}
	return Total;
}

std::vector<std::size_t> nearest_first_order(const TravelMatrix& Minutes, std::span<const std::string> Keys) {
	if (!valid_table(Minutes, Keys)) return {};
	std::vector<std::size_t> Left = stops_by_key(Keys);   // in key order, so a tie keeps the first by key
	std::vector<std::size_t> Order;
	std::size_t From = 0;
	while (!Left.empty()) {
		std::size_t Best = 0;
		for (std::size_t Index = 1; Index < Left.size(); ++Index) {
			if (cost(Minutes, From, Left[Index]) < cost(Minutes, From, Left[Best])) Best = Index;
		}
		From = Left[Best];
		Order.push_back(From);
		Left.erase(Left.begin() + static_cast<std::ptrdiff_t>(Best));
	}
	return Order;
}

std::vector<std::size_t> best_visit_order(const TravelMatrix& Minutes, std::span<const std::string> Keys) {
	if (!valid_table(Minutes, Keys) || Keys.empty()) return {};
	if (Keys.size() > ExactStopLimit) return improved_order(Minutes, Keys);
	return exact_order(Minutes, stops_by_key(Keys));
}

}
