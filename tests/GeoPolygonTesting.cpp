#include "GeoPolygon.h"

#include <cmath>
#include <cstring>
#include <iostream>
#include <limits>

// Headless tests for point-in-polygon and distance-to-edge (SCRUM-206). Run one case by name:
// sggw_geo_polygon_tests <case>. Each case returns the number of failed checks, so 0 means pass.
namespace {

int check(bool Condition, const char* Message) {
	if (!Condition) {
		std::cerr << "FAIL: " << Message << std::endl;
		return 1;
	}
	return 0;
}

// A closed square ring from (South, West) to (North, East).
data::GeoRing square(double South, double West, double North, double East) {
	return {{South, West}, {South, East}, {North, East}, {North, West}, {South, West}};
}

// Inside, outside to the north, and outside to the east of a square.
int square_inside_and_outside() {
	const data::GeoRing Square = square(1.0, 103.0, 2.0, 104.0);
	int Fails = 0;
	Fails += check(data::point_in_ring({1.5, 103.5}, Square), "the centre is inside");
	Fails += check(!data::point_in_ring({2.5, 103.5}, Square), "north of it is outside");
	Fails += check(!data::point_in_ring({1.5, 104.5}, Square), "east of it is outside");
	return Fails;
}

// An L shape: both arms are inside, the notch between them is not.
int concave_shape() {
	const data::GeoRing L{{0.0, 0.0}, {2.0, 0.0}, {2.0, 1.0}, {1.0, 1.0}, {1.0, 2.0}, {0.0, 2.0}, {0.0, 0.0}};
	int Fails = 0;
	Fails += check(data::point_in_ring({1.5, 0.5}, L), "the tall arm is inside");
	Fails += check(data::point_in_ring({0.5, 1.5}, L), "the wide arm is inside");
	Fails += check(!data::point_in_ring({1.5, 1.5}, L), "the notch is outside");
	return Fails;
}

// A point in a hole (e.g. a reservoir) is not in the polygon, but the land around it is.
int hole_is_cut_out() {
	const data::GeoPolygon Island{square(0.0, 0.0, 10.0, 10.0), {square(4.0, 4.0, 6.0, 6.0)}};
	int Fails = 0;
	Fails += check(data::point_in_polygon({2.0, 2.0}, Island), "land around the hole is inside");
	Fails += check(!data::point_in_polygon({5.0, 5.0}, Island), "the hole is outside");
	Fails += check(!data::point_in_polygon({11.0, 5.0}, Island), "beyond the outer ring is outside");
	return Fails;
}

// Too-short rings, NaN points and an empty polygon are never inside.
int bad_input_is_outside() {
	const double Nan = std::numeric_limits<double>::quiet_NaN();
	const data::GeoRing Square = square(1.0, 103.0, 2.0, 104.0);
	int Fails = 0;
	Fails += check(!data::point_in_ring({1.5, 103.5}, {{1.0, 103.0}, {2.0, 104.0}, {1.0, 103.0}}), "a 3-point ring has no inside");
	Fails += check(!data::point_in_ring({Nan, 103.5}, Square), "a NaN latitude is outside");
	Fails += check(!data::point_in_ring({1.5, Nan}, Square), "a NaN longitude is outside");
	Fails += check(!data::point_in_polygon({1.5, 103.5}, data::GeoPolygon{}), "an empty polygon has no inside");
	return Fails;
}

// Distances in meters to the nearest edge: straight off a side, inside, and off a corner.
int distance_to_edges() {
	const double Nan = std::numeric_limits<double>::quiet_NaN();
	const data::GeoRing Block = square(1.30, 103.80, 1.31, 103.81);
	const double PerLat = data::meters_per_degree_latitude();
	const double PerLng = data::meters_per_degree_longitude(1.31);
	int Fails = 0;
	const double North = data::distance_to_ring_m({1.31 + 100.0 / PerLat, 103.805}, Block);
	Fails += check(std::abs(North - 100.0) < 0.5, "100 m north of the top edge measures 100 m");
	const double Centre = data::distance_to_ring_m({1.305, 103.805}, Block);
	Fails += check(std::abs(Centre - 0.005 * data::meters_per_degree_longitude(1.305)) < 1.0,
		"the centre is half a side from the nearest edge");
	const double Corner = data::distance_to_ring_m({1.31 + 100.0 / PerLat, 103.81 + 100.0 / PerLng}, Block);
	Fails += check(std::abs(Corner - 141.42) < 0.5, "100 m north and 100 m east of a corner measures about 141 m");
	Fails += check(std::isinf(data::distance_to_ring_m({1.3, 103.8}, {{1.3, 103.8}})), "a 1-point ring is infinitely far");
	Fails += check(std::isnan(data::distance_to_ring_m({Nan, 103.8}, Block)), "a NaN point gives NaN");
	return Fails;
}

}

int main(int argc, char** argv) {
	if (argc < 2) {
		std::cerr << "usage: sggw_geo_polygon_tests <case>" << std::endl;
		return 2;
	}
	struct Case { const char* m_Name; int (*m_Run)(); };
	const Case Cases[] = {
		{"square_inside_and_outside", square_inside_and_outside},
		{"concave_shape", concave_shape},
		{"hole_is_cut_out", hole_is_cut_out},
		{"bad_input_is_outside", bad_input_is_outside},
		{"distance_to_edges", distance_to_edges},
	};
	for (const Case& Test : Cases) {
		if (std::strcmp(argv[1], Test.m_Name) == 0) return Test.m_Run();
	}
	std::cerr << "unknown case: " << argv[1] << std::endl;
	return 2;
}
