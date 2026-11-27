#pragma once

#include "types.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <map>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

// Persona clustering (SCRUM-307): groups users by what they engage with, so each group can act
// as a persona for the ranker. Plain inputs like ranking.h: the caller loads the interactions
// (synthetic now, Firebase engagement logs later) and supplies every tuning value.
namespace sim {

// Whether an interaction's target is a spot (data/unique_spots.json) or an event (data/events.json).
enum class TargetKind { Spot, Event };

// Going means the user says they'll attend, so it only applies to events.
enum class InteractionAction { Tap, Save, Going };

// One record in the format shared with the Firebase engagement log (M2G06) and
// tests/fixtures/interactions.json: {"user", "kind", "target", "action", "time"}.
struct Interaction {
	std::string m_User;
	TargetKind m_Kind = TargetKind::Spot;
	std::string m_Target;
	InteractionAction m_Action = InteractionAction::Tap;
	std::int64_t m_Time = 0;   // unix seconds
};

// Spot or event id -> its category ids.
using CategoryLookup = std::unordered_map<std::string, std::vector<std::string>>;

// How much each action counts towards a user's likes.
struct ActionWeights {
	double m_Tap = 0.0;
	double m_Save = 0.0;
	double m_Going = 0.0;
};

// One like-vector per user, in the order of Categories. Users are sorted by id.
struct PreferenceVectors {
	std::vector<std::string> m_Users;
	std::vector<std::vector<double>> m_Vectors;
};

// Adds up each user's interactions into a vector over Categories: an interaction adds its
// action's weight, split evenly over its target's categories that are in Categories. The target
// is looked up in Spots or Events by its kind, so a spot and an event may share an id. The vector
// is then scaled to length 1, so how active a user is doesn't matter, only what they like.
// - An unknown target, or one with none of the categories, adds nothing.
// - Going on a spot adds nothing: going is for events only.
// - A weight that isn't a finite number, or is below 0, counts as 0.
// - A user whose interactions add nothing gets an all-zero vector (still listed).
PreferenceVectors preference_vectors(std::span<const Interaction> Interactions, const CategoryLookup& Spots,
	const CategoryLookup& Events, std::span<const std::string> Categories, const ActionWeights& Weights);

// Which cluster each point is in, and each cluster's centre.
struct ClusterResult {
	std::vector<std::size_t> m_Assignments;          // one per point, 0 to Count - 1
	std::vector<std::vector<double>> m_Centroids;
	int m_Iterations = 0;
	bool m_Converged = false;                        // false if it stopped at MaxIterations
};

// Seeded k-means (k-means++ start). The same points, Count and Seed always give the same result,
// on every platform: it uses its own random numbers, not <random>'s distributions.
// - Count is capped at the number of points. No points or a Count of 0 gives an empty result.
// - Clusters are numbered in the order their first point appears, so cluster 0 holds point 0.
// - A point the same distance from two centres goes to the lower-numbered one.
// - A cluster that ends up empty keeps its last centre.
// - Components that aren't finite numbers count as 0.
// Throws std::invalid_argument if the points don't all have the same length.
ClusterResult cluster_kmeans(std::span<const std::vector<double>> Points, std::size_t Count,
	std::uint64_t Seed, int MaxIterations);

// Builders that do the work of preference_vectors and cluster_kmeans a slice at a time (SCRUM-321),
// so a recompute can be spread over update ticks. The one-shot functions above run a builder to
// the end, so a builder always gives exactly their result, whatever the slices.
// step(Budget) does at most Budget units of work and returns how many it did; a unit is one
// interaction or user (preferences) or one point visited in a pass (k-means). The small steps
// between passes (picking a start centre, moving the centres, numbering the clusters) ride along
// with the unit that finishes the pass, and need no budget of their own. Keep calling step until
// done(), then take() the result once.

// Builds preference_vectors. Keeps references to its inputs, which must outlive it.
class PreferenceBuilder {
public:
	PreferenceBuilder(std::span<const Interaction> Interactions, const CategoryLookup& Spots,
		const CategoryLookup& Events, std::span<const std::string> Categories, const ActionWeights& Weights);
	std::size_t step(std::size_t Budget);
	bool done() const { return m_Done; }
	PreferenceVectors take() { return std::move(m_Result); }

private:
	void add(const Interaction& Entry);

	std::span<const Interaction> m_Interactions;
	const CategoryLookup* m_Spots;
	const CategoryLookup* m_Events;
	std::size_t m_CategoryCount;
	std::unordered_map<std::string, std::size_t> m_CategoryIndex;
	ActionWeights m_Weights;            // cleaned: each finite and not below 0
	std::map<std::string, std::vector<double>> m_Totals;   // by user id, so users come out sorted
	std::vector<std::size_t> m_Matched; // scratch: one target's categories that are in Categories
	std::size_t m_Next = 0;             // next interaction to add
	bool m_Adding = true;               // adding interactions, then scaling each user's vector
	std::map<std::string, std::vector<double>>::iterator m_User;
	PreferenceVectors m_Result;
	bool m_Done = false;
};

// Builds cluster_kmeans. Copies the points, or takes them with the vector overload.
// Throws std::invalid_argument if the points don't all have the same length.
class KMeansBuilder {
public:
	KMeansBuilder(std::span<const std::vector<double>> Points, std::size_t Count, std::uint64_t Seed, int MaxIterations);
	KMeansBuilder(std::vector<std::vector<double>>&& Points, std::size_t Count, std::uint64_t Seed, int MaxIterations);
	std::size_t step(std::size_t Budget);
	bool done() const { return m_Phase == Phase::Done; }
	ClusterResult take() { return std::move(m_Result); }

private:
	// Clean the points, then k-means++ (a distance pass and a pick pass per centre), then
	// iterations of assign and move, and a last assign if it stopped at MaxIterations.
	enum class Phase { Clean, StartDistances, StartPick, Assign, Move, FinalAssign, Done };

	void visit(std::size_t Index);
	void finish_pass();
	void add_centre(std::size_t Pick);
	void begin(Phase Next);

	std::vector<std::vector<double>> m_Points;
	std::size_t m_Count = 0;
	std::uint64_t m_Random;             // SplitMix64 state
	int m_Limit = 1;
	Phase m_Phase = Phase::Done;
	std::size_t m_Next = 0;             // next point in the current pass
	// k-means++ start.
	std::vector<bool> m_Used;
	std::vector<double> m_Nearest;      // each point's squared distance to its nearest centre so far
	double m_Total = 0.0;
	double m_Target = 0.0;
	std::size_t m_Pick = 0;
	// Iterations.
	int m_Iteration = 0;
	bool m_Changed = false;
	std::vector<std::vector<double>> m_Sums;
	std::vector<std::size_t> m_Sizes;
	ClusterResult m_Result;
};

// A cluster centre as a profile the ranker can use, scaled so the top category is 1. An all-zero
// centre gives every category 0.
AffinityProfile cluster_profile(std::span<const double> Centroid, std::span<const std::string> Categories);

// Fingerprint of the assignments (FNV-1a), for comparing runs.
std::uint64_t clustering_hash(const ClusterResult& Result);

// The centre nearest to Point (squared distance, lower number wins a tie), the same rule
// cluster_kmeans's last pass uses, so a point it clustered gets its own cluster back. For placing
// a user against centres made elsewhere (SCRUM-380). None if there are no centres or a centre's
// length differs from Point's.
std::optional<std::size_t> nearest_cluster(std::span<const double> Point, std::span<const std::vector<double>> Centroids);

}
