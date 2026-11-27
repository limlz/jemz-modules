#pragma once

#include <string>
#include <unordered_map>
#include <vector>

// The ranking types the modules share. In the full app these sit in the ranker's header next to
// the scoring code; only the plain data types are needed here.
namespace sim {

// One spot to rank, distance is from the user in meters.
struct RankCandidate {
	std::string m_Id;
	double m_DistanceMeters = 0.0;
	double m_AverageRating = 0.0;
	int m_RatingCount = 0;
	std::vector<std::string> m_Categories;   // category ids, e.g. "food_drink"
	// 0 to 1: how much the user's cluster-mates engaged with this spot (collaborative.h).
	double m_Collaborative = 0.0;
	// 0 to 1: how busy the spot is lately, from engagement (recent_trending in recompute.h).
	double m_RecentTrending = 0.0;
};

// Category id -> how much the user (or persona) likes it, 0 to 1.
using AffinityProfile = std::unordered_map<std::string, double>;

// A ranked spot with its total score and the factor scores that made it up.
struct RankedResult {
	std::string m_Id;
	double m_Score = 0.0;
	double m_DistanceScore = 0.0;
	double m_TrendingScore = 0.0;
	double m_AffinityScore = 0.0;
	double m_CollaborativeScore = 0.0;
};

}
