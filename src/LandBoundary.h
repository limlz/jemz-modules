// LandBoundary.h
// Brief: Singapore's land outline (SCRUM-206), loaded from data/singapore_boundary.json, and
// the check for whether a position is on land in Singapore.
#pragma once

#include "GeoPoint.h"
#include "GeoPolygon.h"

#include <string>
#include <vector>

namespace data {

// A latitude and longitude box, the cheap first check before the polygon test.
struct BoundingBox {
	double MinLatitude = 0.0;
	double MaxLatitude = 0.0;
	double MinLongitude = 0.0;
	double MaxLongitude = 0.0;
};

// The land areas of Singapore, and how far off the coast still counts as Singapore.
struct LandBoundary {
	std::vector<GeoPolygon> m_Polygons;
	double m_CoastMarginMeters = 0.0;
};

// Loads a boundary file. Throws std::runtime_error naming the file and the problem when it
// can't be read or a field is missing, the wrong type, or out of range.
LandBoundary load_land_boundary(const std::string& Path);

// Loads data/singapore_boundary.json.
LandBoundary load_land_boundary();

// True if Point is on land in Singapore: inside Box (cheap first check), then inside a land
// area or within the coast margin of one. False for NaN points and for an empty boundary.
bool is_in_singapore(const GeoPoint& Point, const BoundingBox& Box, const LandBoundary& Land);

}