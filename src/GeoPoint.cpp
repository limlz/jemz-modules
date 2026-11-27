#include "GeoPoint.h"
#include <cmath>

namespace data {
	namespace {
		constexpr double PI = 3.14159265358979323846; // Value of Pi

		double to_radians(double Degrees) {
			return Degrees * (PI / 180.0);
		}
	}

	double haversine_distance_m(const GeoPoint& PointA, const GeoPoint& PointB) {
		double LatARad = to_radians(PointA.Latitude);
		double LatBRad = to_radians(PointB.Latitude);
		double DeltaLat = to_radians(PointB.Latitude - PointA.Latitude);
		double DeltaLon = to_radians(PointB.Longitude - PointA.Longitude);

		double H =	std::sin(DeltaLat / 2) * std::sin(DeltaLat / 2) +
					std::cos(LatARad) * std::cos(LatBRad) *
					std::sin(DeltaLon / 2) * std::sin(DeltaLon / 2);

		double C = 2 * std::atan2(std::sqrt(H), std::sqrt(1 - H));
		return EarthRadiusMeters * C;
	}
	
	double meters_per_degree_latitude() {
		return 111320.0;
	}

	double meters_per_degree_longitude(double Latitude) {
		return 111320.0 * std::cos(to_radians(Latitude));
	}
}