#include "GeoPolygon.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace data {


    bool point_in_ring(const GeoPoint& Point, const GeoRing& Ring) {
        if (Ring.size() < 4) return false;
        // Cast a ray east from Point and count how many edges it crosses: odd means inside.
        // Longitude is x and latitude is y. Comparisons with NaN are false, so NaN is outside.
        bool Inside = false;
        for (std::size_t Index = 0; Index + 1 < Ring.size(); ++Index) {
            const GeoPoint& A = Ring[Index];
            const GeoPoint& B = Ring[Index + 1];
            if ((A.Latitude > Point.Latitude) != (B.Latitude > Point.Latitude)) {
                const double CrossLongitude = A.Longitude
                    + (Point.Latitude - A.Latitude) * (B.Longitude - A.Longitude) / (B.Latitude - A.Latitude);
                if (Point.Longitude < CrossLongitude) Inside = !Inside;
            }
        }
        return Inside;
    }

    bool point_in_polygon(const GeoPoint& Point, const GeoPolygon& Polygon) {
        if (!point_in_ring(Point, Polygon.Outer)) return false;
        for (const GeoRing& Hole : Polygon.Holes) {
            if (point_in_ring(Point, Hole)) return false;
        }
        return true;
    }


    double distance_to_ring_m(const GeoPoint& Point, const GeoRing& Ring) {
        if (Ring.size() < 2) return std::numeric_limits<double>::infinity();
        // Flat map in meters with Point at the origin.
        const double MetersX = meters_per_degree_longitude(Point.Latitude);
        const double MetersY = meters_per_degree_latitude();
        double Best = std::numeric_limits<double>::infinity();
        for (std::size_t Index = 0; Index + 1 < Ring.size(); ++Index) {
            const double AX = (Ring[Index].Longitude - Point.Longitude) * MetersX;
            const double AY = (Ring[Index].Latitude - Point.Latitude) * MetersY;
            const double BX = (Ring[Index + 1].Longitude - Point.Longitude) * MetersX;
            const double BY = (Ring[Index + 1].Latitude - Point.Latitude) * MetersY;
            // Closest point on segment AB to the origin.
            const double DX = BX - AX;
            const double DY = BY - AY;
            const double LengthSquared = DX * DX + DY * DY;
            const double T = LengthSquared > 0.0 ? std::clamp(-(AX * DX + AY * DY) / LengthSquared, 0.0, 1.0) : 0.0;
            Best = std::min(Best, std::hypot(AX + T * DX, AY + T * DY));
        }
        return std::isfinite(Point.Latitude) && std::isfinite(Point.Longitude) ? Best : std::numeric_limits<double>::quiet_NaN();
    }
}