#include "travel_times.h"

#include <cmath>
#include <limits>
#include <optional>

namespace sim {

namespace {

// A coordinate in millionths of a degree, or nothing if it can't be one.
std::optional<std::int64_t> millionths(double Degrees) {
	if (!std::isfinite(Degrees) || std::fabs(Degrees) > 360.0) return std::nullopt;
	return std::llround(Degrees * 1e6);
}

}

void TravelTimes::set(const data::GeoPoint& From, const data::GeoPoint& To, double Minutes) {
	if (!std::isfinite(Minutes) || Minutes < 0.0) return;
	const auto A = millionths(From.Latitude), B = millionths(From.Longitude);
	const auto C = millionths(To.Latitude), D = millionths(To.Longitude);
	if (!A || !B || !C || !D) return;
	if (m_Minutes.size() >= MaxLegs) m_Minutes.clear();
	m_Minutes[{*A, *B, *C, *D}] = Minutes;
}

double TravelTimes::minutes(const data::GeoPoint& From, const data::GeoPoint& To) const {
	const auto A = millionths(From.Latitude), B = millionths(From.Longitude);
	const auto C = millionths(To.Latitude), D = millionths(To.Longitude);
	if (!A || !B || !C || !D) return std::numeric_limits<double>::quiet_NaN();
	const auto Found = m_Minutes.find({*A, *B, *C, *D});
	return Found == m_Minutes.end() ? std::numeric_limits<double>::quiet_NaN() : Found->second;
}

}
