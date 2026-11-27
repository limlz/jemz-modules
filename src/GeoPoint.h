#pragma once

namespace data {

// A latitude and longitude in degrees.
struct GeoPoint {
	double Latitude;
	double Longitude;
};

// The Earth's mean radius, used by haversine_distance_m.
constexpr double EarthRadiusMeters = 6371000.0;

// Great-circle distance in meters, using the haversine formula.
double haversine_distance_m(const GeoPoint& PointA, const GeoPoint& PointB);

// Meters per degree of latitude.
double meters_per_degree_latitude();

// Meters per degree of longitude at a given latitude.
double meters_per_degree_longitude(double Latitude);

}
