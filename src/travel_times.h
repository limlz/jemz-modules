#pragma once

#include "GeoPoint.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>

// Travel minutes between places from a routing service (OneMap, SCRUM-325), kept so the itinerary
// solver can use them: build_itinerary's m_TravelMinutes looks them up here. No GL, no ECS, no clock.
namespace sim {

class TravelTimes {
public:
	// The most legs kept. Past it everything is dropped and refilled as it is asked for again,
	// which keeps memory bounded however long the page stays open.
	static constexpr std::size_t MaxLegs = 20000;

	// Records the minutes from From to To. Places are matched to 6 decimal places (about 0.1 m). A
	// value that isn't a finite number, or is below 0, is ignored, and so is a non-finite place.
	void set(const data::GeoPoint& From, const data::GeoPoint& To, double Minutes);

	// The minutes from From to To, or NaN if none were recorded (build_itinerary then times that
	// leg as a straight-line walk).
	double minutes(const data::GeoPoint& From, const data::GeoPoint& To) const;

	std::size_t size() const { return m_Minutes.size(); }
	bool empty() const { return m_Minutes.empty(); }
	void clear() { m_Minutes.clear(); }

private:
	using Key = std::array<std::int64_t, 4>;   // from latitude, from longitude, to latitude, to longitude, in millionths
	std::map<Key, double> m_Minutes;
};

}
