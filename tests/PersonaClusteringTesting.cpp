#include "persona_clustering.h"
#include "types.h"

#include <cmath>
#include <cstring>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

// Headless tests for persona clustering (SCRUM-307). Run one case by name:
// sggw_persona_clustering_tests <case>. Each case returns the number of failed checks, so 0 means pass.
namespace {

int check(bool Condition, const char* Message) {
	if (!Condition) {
		std::cerr << "FAIL: " << Message << std::endl;
		return 1;
	}
	return 0;
}

bool near(double First, double Second) { return std::fabs(First - Second) < 1e-9; }

// Tap 1, save 2, going 2: the weights the dataset check (scripts/check_interactions.py) uses.
const sim::ActionWeights Weights{1.0, 2.0, 2.0};

sim::Interaction on_spot(const char* User, const char* Spot, sim::InteractionAction Action, std::int64_t Time) {
	return {User, sim::TargetKind::Spot, Spot, Action, Time};
}
constexpr std::uint64_t Seed = 307;
constexpr int MaxIterations = 100;

double length(const std::vector<double>& Vector) {
	double Sum = 0.0;
	for (double Value : Vector) Sum += Value * Value;
	return std::sqrt(Sum);
}

bool assignments_in_range(const sim::ClusterResult& Result, std::size_t Points) {
	if (Result.m_Assignments.size() != Points) return false;
	for (std::size_t Cluster : Result.m_Assignments) {
		if (Cluster >= Result.m_Centroids.size()) return false;
	}
	return true;
}

// Two tight groups: around (1, 0) and around (0, 1).
std::vector<std::vector<double>> two_groups() {
	return {{1.0, 0.0}, {0.0, 1.0}, {0.95, 0.05}, {0.05, 0.95}, {0.9, 0.1}, {0.1, 0.9}};
}

// 200 points spread over 4 dimensions, without <random> so they are the same everywhere.
std::vector<std::vector<double>> spread_points() {
	std::vector<std::vector<double>> Points;
	for (int Index = 0; Index < 200; ++Index) {
		Points.push_back({std::fmod(Index * 0.618, 1.0), std::fmod(Index * 0.414, 1.0),
			std::fmod(Index * 0.732, 1.0), std::fmod(Index * 0.236, 1.0)});
	}
	return Points;
}

// --- Cases ---

int preference_vectors_add_and_scale() {
	const std::vector<std::string> Categories{"food_drink", "music"};
	const sim::CategoryLookup Spots{{"a", {"food_drink"}}, {"b", {"food_drink", "music"}}};
	const std::vector<sim::Interaction> Records{
		on_spot("u2", "a", sim::InteractionAction::Tap, 1),
		on_spot("u1", "a", sim::InteractionAction::Save, 2),
		on_spot("u1", "b", sim::InteractionAction::Tap, 3),
	};
	const sim::PreferenceVectors Result = sim::preference_vectors(Records, Spots, sim::CategoryLookup{}, Categories, Weights);
	int Fails = 0;
	Fails += check(Result.m_Users == std::vector<std::string>{"u1", "u2"}, "users are sorted by id");
	// u1: save on a (2 food) + tap on b (0.5 food, 0.5 music) = (2.5, 0.5), then length 1.
	const double Length = std::sqrt(2.5 * 2.5 + 0.5 * 0.5);
	Fails += check(near(Result.m_Vectors[0][0], 2.5 / Length) && near(Result.m_Vectors[0][1], 0.5 / Length),
		"a save counts twice a tap and a two-category spot splits its weight");
	Fails += check(near(length(Result.m_Vectors[0]), 1.0) && near(length(Result.m_Vectors[1]), 1.0),
		"every vector has length 1");
	Fails += check(near(Result.m_Vectors[1][0], 1.0) && near(Result.m_Vectors[1][1], 0.0),
		"activity level doesn't matter, only what the user likes");
	return Fails;
}

int preference_vectors_skip_what_they_cant_use() {
	const std::vector<std::string> Categories{"food_drink", "music"};
	const sim::CategoryLookup Spots{{"a", {"food_drink"}}, {"c", {"not_a_category"}}, {"d", {}}};
	const std::vector<sim::Interaction> Records{
		on_spot("u1", "missing", sim::InteractionAction::Tap, 1),
		on_spot("u1", "c", sim::InteractionAction::Tap, 2),
		on_spot("u1", "d", sim::InteractionAction::Save, 3),
		on_spot("u2", "a", sim::InteractionAction::Save, 4),
	};
	int Fails = 0;
	const sim::PreferenceVectors Result = sim::preference_vectors(Records, Spots, sim::CategoryLookup{}, Categories, Weights);
	Fails += check(Result.m_Users.size() == 2 && length(Result.m_Vectors[0]) == 0.0,
		"a user with only unknown spots or categories is listed with an all-zero vector");

	const double NaN = std::numeric_limits<double>::quiet_NaN();
	const sim::PreferenceVectors Bad = sim::preference_vectors(Records, Spots, sim::CategoryLookup{}, Categories, {NaN, -1.0, NaN});
	Fails += check(length(Bad.m_Vectors[1]) == 0.0, "weights that are NaN or below 0 count as 0");
	Fails += check(sim::preference_vectors({}, Spots, sim::CategoryLookup{}, Categories, Weights).m_Users.empty(),
		"no interactions gives no users");
	return Fails;
}

int preference_vectors_events_and_going() {
	const std::vector<std::string> Categories{"food_drink", "music"};
	// The same id in both files: the record's kind decides which one it means.
	const sim::CategoryLookup Spots{{"x", {"food_drink"}}};
	const sim::CategoryLookup Events{{"x", {"music"}}};
	const std::vector<sim::Interaction> Records{
		on_spot("u1", "x", sim::InteractionAction::Tap, 1),
		{"u1", sim::TargetKind::Event, "x", sim::InteractionAction::Going, 2},
		on_spot("u1", "x", sim::InteractionAction::Going, 3),   // going on a spot: not allowed
		{"u2", sim::TargetKind::Event, "missing", sim::InteractionAction::Save, 4},
	};
	const sim::PreferenceVectors Result = sim::preference_vectors(Records, Spots, Events, Categories, Weights);
	int Fails = 0;
	// u1: tap on spot x (1 food) + going to event x (2 music) = (1, 2), then length 1.
	const double Length = std::sqrt(5.0);
	Fails += check(near(Result.m_Vectors[0][0], 1.0 / Length) && near(Result.m_Vectors[0][1], 2.0 / Length),
		"an event's categories come from the event lookup, and going uses the going weight");
	Fails += check(length(Result.m_Vectors[1]) == 0.0, "an unknown event adds nothing");
	const sim::PreferenceVectors NoGoing = sim::preference_vectors(Records, Spots, Events, Categories, {1.0, 2.0, 0.0});
	Fails += check(near(NoGoing.m_Vectors[0][0], 1.0) && near(NoGoing.m_Vectors[0][1], 0.0),
		"going on a spot adds nothing, even with a going weight");
	return Fails;
}

int kmeans_empty_input() {
	const std::vector<std::vector<double>> None;
	int Fails = 0;
	Fails += check(sim::cluster_kmeans(None, 3, Seed, MaxIterations).m_Assignments.empty(), "no points gives an empty result");
	const sim::ClusterResult Zero = sim::cluster_kmeans(two_groups(), 0, Seed, MaxIterations);
	Fails += check(Zero.m_Assignments.empty() && Zero.m_Centroids.empty(), "a count of 0 gives an empty result");
	return Fails;
}

int kmeans_separates_clear_groups() {
	const sim::ClusterResult Result = sim::cluster_kmeans(two_groups(), 2, Seed, MaxIterations);
	int Fails = 0;
	Fails += check(Result.m_Converged, "two clear groups converge");
	Fails += check(Result.m_Assignments == std::vector<std::size_t>{0, 1, 0, 1, 0, 1}, "each group gets its own cluster");
	Fails += check(near(Result.m_Centroids[0][0], 0.95) && near(Result.m_Centroids[1][1], 0.95),
		"centres sit at each group's mean");
	return Fails;
}

int kmeans_count_capped_and_duplicates() {
	const std::vector<std::vector<double>> Same{{0.5, 0.5}, {0.5, 0.5}, {0.5, 0.5}};
	const sim::ClusterResult Result = sim::cluster_kmeans(Same, 5, Seed, MaxIterations);
	int Fails = 0;
	Fails += check(Result.m_Centroids.size() == 3, "count is capped at the number of points");
	Fails += check(Result.m_Assignments == std::vector<std::size_t>{0, 0, 0}, "identical points share a cluster");
	Fails += check(Result.m_Converged, "identical points still converge");
	return Fails;
}

int kmeans_same_seed_same_result() {
	const std::vector<std::vector<double>> Points = spread_points();
	const sim::ClusterResult First = sim::cluster_kmeans(Points, 6, Seed, MaxIterations);
	const sim::ClusterResult Second = sim::cluster_kmeans(Points, 6, Seed, MaxIterations);
	int Fails = 0;
	Fails += check(First.m_Assignments == Second.m_Assignments && First.m_Centroids == Second.m_Centroids,
		"the same seed gives the same clusters and centres");
	Fails += check(sim::clustering_hash(First) == sim::clustering_hash(Second), "the same seed gives the same hash");
	for (std::uint64_t Other = 1; Other <= 20; ++Other) {
		if (!assignments_in_range(sim::cluster_kmeans(Points, 6, Other, MaxIterations), Points.size())) {
			Fails += check(false, "every seed puts every point in a valid cluster");
			break;
		}
	}
	return Fails;
}

int kmeans_numbered_by_first_point() {
	const sim::ClusterResult Result = sim::cluster_kmeans(spread_points(), 6, Seed, MaxIterations);
	std::size_t Seen = 0;
	bool InOrder = Result.m_Assignments[0] == 0;
	for (std::size_t Cluster : Result.m_Assignments) {
		if (Cluster > Seen) InOrder = InOrder && Cluster == Seen + 1;
		Seen = std::max(Seen, Cluster);
	}
	return check(InOrder, "clusters are numbered in the order their first point appears");
}

int kmeans_bad_input() {
	int Fails = 0;
	bool Threw = false;
	try {
		const std::vector<std::vector<double>> Mixed{{1.0, 0.0}, {1.0}};
		sim::cluster_kmeans(Mixed, 2, Seed, MaxIterations);
	} catch (const std::invalid_argument&) {
		Threw = true;
	}
	Fails += check(Threw, "points of different lengths throw invalid_argument");

	const double NaN = std::numeric_limits<double>::quiet_NaN();
	const double Inf = std::numeric_limits<double>::infinity();
	const std::vector<std::vector<double>> Odd{{NaN, 0.0}, {0.0, 0.0}, {Inf, 1.0}, {0.0, 1.0}};
	const sim::ClusterResult Result = sim::cluster_kmeans(Odd, 2, Seed, MaxIterations);
	Fails += check(Result.m_Assignments == std::vector<std::size_t>{0, 0, 1, 1}, "NaN and infinity count as 0");
	return Fails;
}

int kmeans_stops_at_max_iterations() {
	const std::vector<std::vector<double>> Points = spread_points();
	int Fails = 0;
	for (int Limit : {1, 0, -5}) {
		const sim::ClusterResult Result = sim::cluster_kmeans(Points, 6, Seed, Limit);
		Fails += check(Result.m_Iterations == 1 && !Result.m_Converged && assignments_in_range(Result, Points.size()),
			"a limit of 1 or less runs once and still assigns every point");
	}
	return Fails;
}

int cluster_profile_scales_to_one() {
	const std::vector<std::string> Categories{"a", "b", "c"};
	int Fails = 0;
	const sim::AffinityProfile Profile = sim::cluster_profile(std::vector<double>{0.2, 0.8, 0.4}, Categories);
	Fails += check(near(Profile.at("b"), 1.0) && near(Profile.at("a"), 0.25) && near(Profile.at("c"), 0.5),
		"the top category becomes 1 and the rest scale with it");
	const sim::AffinityProfile Zero = sim::cluster_profile(std::vector<double>{0.0, 0.0, 0.0}, Categories);
	Fails += check(Zero.size() == 3 && Zero.at("a") == 0.0 && Zero.at("b") == 0.0, "an all-zero centre gives all 0");
	const double NaN = std::numeric_limits<double>::quiet_NaN();
	const sim::AffinityProfile Odd = sim::cluster_profile(std::vector<double>{NaN, -1.0, 0.5}, Categories);
	Fails += check(Odd.at("a") == 0.0 && Odd.at("b") == 0.0 && near(Odd.at("c"), 1.0), "NaN and negative values become 0");
	return Fails;
}

}

int main(int argc, char** argv) {
	if (argc < 2) {
		std::cerr << "usage: sggw_persona_clustering_tests <case>" << std::endl;
		return 2;
	}
	struct Case { const char* m_Name; int (*m_Run)(); };
	const Case Cases[] = {
		{"preference_vectors_add_and_scale", preference_vectors_add_and_scale},
		{"preference_vectors_skip_what_they_cant_use", preference_vectors_skip_what_they_cant_use},
		{"preference_vectors_events_and_going", preference_vectors_events_and_going},
		{"kmeans_empty_input", kmeans_empty_input},
		{"kmeans_separates_clear_groups", kmeans_separates_clear_groups},
		{"kmeans_count_capped_and_duplicates", kmeans_count_capped_and_duplicates},
		{"kmeans_same_seed_same_result", kmeans_same_seed_same_result},
		{"kmeans_numbered_by_first_point", kmeans_numbered_by_first_point},
		{"kmeans_bad_input", kmeans_bad_input},
		{"kmeans_stops_at_max_iterations", kmeans_stops_at_max_iterations},
		{"cluster_profile_scales_to_one", cluster_profile_scales_to_one},
	};
	for (const Case& Test : Cases) {
		if (std::strcmp(argv[1], Test.m_Name) != 0) continue;
		// A thrown error (e.g. a fixture in the wrong format) fails the case with its message,
		// instead of abort() and, in a Windows Debug build, a dialog that waits for a click.
		try {
			return Test.m_Run();
		} catch (const std::exception& Error) {
			std::cerr << "FAIL: " << Test.m_Name << " threw: " << Error.what() << std::endl;
			return 1;
		}
	}
	std::cerr << "unknown case: " << argv[1] << std::endl;
	return 2;
}
