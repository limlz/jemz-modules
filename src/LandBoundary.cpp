#include "LandBoundary.h"

#include <nlohmann/json.hpp>

#include <cmath>
#include <fstream>
#include <stdexcept>

using json = nlohmann::json;

namespace data {

namespace {
// Throws "<path>: <where> <problem>" so a bad file says exactly what is wrong.
[[noreturn]] void fail(const std::string& Path, const std::string& Where, const std::string& Problem) {
	throw std::runtime_error(Path + ": " + Where + " " + Problem);
}

// A ring is a closed array of [longitude, latitude] pairs.
GeoRing read_ring(const json& RingJson, const std::string& Path, const std::string& Where) {
	if (!RingJson.is_array() || RingJson.size() < 4) fail(Path, Where, "must be an array of at least 4 points");
	GeoRing Ring;
	Ring.reserve(RingJson.size());
	for (std::size_t Index = 0; Index < RingJson.size(); ++Index) {
		const json& PointJson = RingJson[Index];
		const std::string At = Where + "[" + std::to_string(Index) + "]";
		if (!PointJson.is_array() || PointJson.size() != 2 || !PointJson[0].is_number() || !PointJson[1].is_number()) {
			fail(Path, At, "must be [longitude, latitude]");
		}
		const GeoPoint Point{PointJson[1].get<double>(), PointJson[0].get<double>()};
		if (!std::isfinite(Point.Latitude) || !std::isfinite(Point.Longitude)
			|| std::abs(Point.Latitude) > 90.0 || std::abs(Point.Longitude) > 180.0) {
			fail(Path, At, "is not a valid coordinate");
		}
		Ring.push_back(Point);
	}
	if (Ring.front().Latitude != Ring.back().Latitude || Ring.front().Longitude != Ring.back().Longitude) {
		fail(Path, Where, "must end on its first point");
	}
	return Ring;
}
}

LandBoundary load_land_boundary(const std::string& Path) {
	std::ifstream File(Path);
	if (!File) throw std::runtime_error("Failed to open file: " + Path);
	json Data;
	try {
		File >> Data;
	} catch (const std::exception& Error) {
		throw std::runtime_error(Path + ": invalid JSON: " + Error.what());
	}

	if (!Data.is_object() || !Data.contains("boundary") || !Data["boundary"].is_object()) {
		fail(Path, "boundary", "missing required object");
	}
	const json& Boundary = Data["boundary"];
	if (!Boundary.contains("coast_margin_m") || !Boundary["coast_margin_m"].is_number()) {
		fail(Path, "boundary.coast_margin_m", "missing required number");
	}
	if (!Boundary.contains("polygons") || !Boundary["polygons"].is_array() || Boundary["polygons"].empty()) {
		fail(Path, "boundary.polygons", "must be a non-empty array");
	}

	LandBoundary Land;
	Land.m_CoastMarginMeters = Boundary["coast_margin_m"].get<double>();
	if (!std::isfinite(Land.m_CoastMarginMeters) || Land.m_CoastMarginMeters < 0.0) {
		fail(Path, "boundary.coast_margin_m", "must be >= 0");
	}
	const json& Polygons = Boundary["polygons"];
	for (std::size_t Index = 0; Index < Polygons.size(); ++Index) {
		const std::string At = "boundary.polygons[" + std::to_string(Index) + "]";
		const json& PolygonJson = Polygons[Index];
		if (!PolygonJson.is_object() || !PolygonJson.contains("outer")) fail(Path, At + ".outer", "missing required ring");
		GeoPolygon Polygon;
		Polygon.Outer = read_ring(PolygonJson["outer"], Path, At + ".outer");
		if (PolygonJson.contains("holes")) {
			const json& Holes = PolygonJson["holes"];
			if (!Holes.is_array()) fail(Path, At + ".holes", "must be an array");
			for (std::size_t Hole = 0; Hole < Holes.size(); ++Hole) {
				Polygon.Holes.push_back(read_ring(Holes[Hole], Path, At + ".holes[" + std::to_string(Hole) + "]"));
			}
		}
		Land.m_Polygons.push_back(std::move(Polygon));
	}
	return Land;
}

LandBoundary load_land_boundary() {
	return load_land_boundary(std::string(SGGW_DATA_DIR) + "/singapore_boundary.json");
}

bool is_in_singapore(const GeoPoint& Point, const BoundingBox& Box, const LandBoundary& Land) {
	if (!std::isfinite(Point.Latitude) || !std::isfinite(Point.Longitude)) return false;
	// The box is cheap and rules out most of the world before any polygon maths.
	if (Point.Latitude < Box.MinLatitude || Point.Latitude > Box.MaxLatitude
		|| Point.Longitude < Box.MinLongitude || Point.Longitude > Box.MaxLongitude) {
		return false;
	}
	for (const GeoPolygon& Polygon : Land.m_Polygons) {
		if (point_in_polygon(Point, Polygon)) return true;
	}
	// Not on land: still Singapore if it is just off a coast (beaches, piers, GPS error).
	for (const GeoPolygon& Polygon : Land.m_Polygons) {
		if (distance_to_ring_m(Point, Polygon.Outer) <= Land.m_CoastMarginMeters) return true;
		for (const GeoRing& Hole : Polygon.Holes) {
			if (distance_to_ring_m(Point, Hole) <= Land.m_CoastMarginMeters) return true;
		}
	}
	return false;
}

}