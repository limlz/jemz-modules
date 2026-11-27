#pragma once

#include <cstddef>
#include <span>
#include <string>
#include <vector>

// Itinerary solver (SCRUM-325): the visit order with the least total travel time. Works on a
// table of travel minutes, so straight-line walking times and OneMap travel times plug in the same
// way. No GL, no ECS, no clock.
namespace sim {

// Travel minutes between points: row = from, column = to. Point 0 is the start, points 1 to n are
// the stops. A value that isn't a finite number, or is below 0, means "no route": it is used only
// when there's no other way, and then counts as a very long trip.
using TravelMatrix = std::vector<std::vector<double>>;

// Up to this many stops the order is exact (every order is considered, with dynamic programming).
// Above it, nearest-first is improved by reversing stretches of the route while that shortens it.
inline constexpr std::size_t ExactStopLimit = 12;

// The order to visit stops 1 to n so the total travel time from the start through every stop once
// is as small as possible (the route ends at the last stop; it doesn't return). Returns the stop
// numbers in visit order, each once.
// - Orders that take the same time go to the one whose stops come first by Keys (Keys[i - 1] for
//   stop i, e.g. spot ids), so the input order never changes the result.
// - An empty or non-square table, or Keys of the wrong size, gives an empty order.
std::vector<std::size_t> best_visit_order(const TravelMatrix& Minutes, std::span<const std::string> Keys);

// Total travel minutes of Order (stop numbers) from the start, with "no route" counted as in
// best_visit_order. For comparing orders in tests and the benchmark.
double order_minutes(const TravelMatrix& Minutes, std::span<const std::size_t> Order);

// The order nearest-first gives (the M1 itinerary): always the closest unvisited stop next, ties by
// Keys. Kept so tests and the benchmark can show how much the solver saves.
std::vector<std::size_t> nearest_first_order(const TravelMatrix& Minutes, std::span<const std::string> Keys);

}
