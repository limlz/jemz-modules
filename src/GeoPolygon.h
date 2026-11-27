#pragma once

#include "GeoPoint.h"

#include <vector>

namespace data {
    
// A closed ring of points, first point repeated at the end (as in GeoJSON).
using GeoRing = std::vector<GeoPoint>;

// An area of land: an outer ring, minus any holes cut out of it (e.g. inland water).
struct GeoPolygon {
    GeoRing Outer;
    std::vector<GeoRing> Holes;
};


// True if Point is inside Ring (even-odd rule). False for rings under 4 points and NaN points.
bool point_in_ring(const GeoPoint& Point, const GeoRing& Ring);

// True if Point is inside the outer ring and not inside any hole.
bool point_in_polygon(const GeoPoint& Point, const GeoPolygon& Polygon);

// Shortest distance in meters from Point to any edge of Ring. Uses a flat map around Point,
// which is accurate to well under a meter over a few kilometers near the equator.
// Infinity for rings under 2 points; NaN for a NaN point.
double distance_to_ring_m(const GeoPoint& Point, const GeoRing& Ring);

}