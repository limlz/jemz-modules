#pragma once

#include "collaborative.h"
#include "persona_clustering.h"
#include "types.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

// Background recompute (SCRUM-321): rebuilds the user clusters (SCRUM-307), each cluster's
// engagement for the collaborative boost (SCRUM-308) and the trending spots, a slice per update
// tick, on the main thread. No threads, so the web build and the single-threaded ECS and logger
// stay safe. Searches keep using the last finished model until the new one is swapped in.
// Plain inputs like the rest of sim/: the caller loads the interactions and supplies the settings.
namespace sim {

// Spot id -> 0 to 1: how much engagement the spot had in the trending window, relative to the
// most engaged spot (which scores 1). Spots with none are left out.
using TrendingScores = SpotWeights;

// Trending from engagement: each spot record within WindowSeconds of the newest record adds its
// action's weight to that spot, and the totals are scaled so the top spot is 1. The window counts
// back from the newest record rather than the clock, so the same records always give the same
// scores. Event records, weights that aren't above 0, and a window that isn't above 0 add nothing.
TrendingScores recent_trending(std::span<const Interaction> Interactions, const ActionWeights& Weights,
	std::int64_t WindowSeconds);

// Builds recent_trending a slice at a time, like PreferenceBuilder: step(Budget) does at most
// Budget units (one interaction or spot) and returns how many it did. Keeps a reference to the
// interactions, which must outlive it.
class TrendingBuilder {
public:
	TrendingBuilder(std::span<const Interaction> Interactions, const ActionWeights& Weights, std::int64_t WindowSeconds);
	std::size_t step(std::size_t Budget);
	bool done() const { return m_Phase == Phase::Done; }
	TrendingScores take() { return std::move(m_Result); }

private:
	// Newest: find the newest spot record. Sum: add up the window. Highest, Scale: scale to the top spot.
	enum class Phase { Newest, Sum, Highest, Scale, Done };

	std::size_t pass_size() const;
	void visit(std::size_t Index);
	void finish_pass();

	std::span<const Interaction> m_Interactions;
	ActionWeights m_Weights;
	std::int64_t m_Window;
	Phase m_Phase = Phase::Newest;
	std::size_t m_Next = 0;
	bool m_HasNewest = false;
	std::int64_t m_Newest = 0;
	std::vector<std::pair<std::string, double>> m_Totals;      // spot -> total, in first-seen order
	std::unordered_map<std::string, std::size_t> m_IndexOf;   // spot -> position in m_Totals
	double m_Highest = 0.0;
	TrendingScores m_Result;
};

// Moves every record's time by the same amount so the newest lands on Newest (SCRUM-321). The
// gaps between records stay the same, so clusters and the collaborative boost don't change;
// only the trending window, which counts back from the newest record, moves to Newest. The app
// shifts the loaded records to the moment it loads them, so its live taps fall in the same
// window. No records is fine.
void shift_times(std::span<Interaction> Records, std::int64_t Newest);

// What a recompute works from. Shared, so a recompute in progress keeps its own copy alive even
// if the app loads newer data meanwhile.
struct RecomputeInputs {
	std::vector<Interaction> m_Interactions;
	CategoryLookup m_Spots;
	CategoryLookup m_Events;
	std::vector<std::string> m_Categories;
};

struct RecomputeSettings {
	std::size_t m_ClusterCount = 0;
	std::uint64_t m_Seed = 0;
	int m_MaxIterations = 0;
	ActionWeights m_Actions;
	std::int64_t m_TrendingWindowSeconds = 0;
};

// What a finished recompute gives: the users' preference vectors, their clusters, each cluster's
// engagement, and the trending scores.
struct EngagementModel {
	PreferenceVectors m_Users;
	ClusterResult m_Clusters;
	ClusterEngagement m_Engagement;
	TrendingScores m_Trending;
};

// The whole recompute in one go: the result a sliced Recompute gives, whatever its slices.
EngagementModel recompute_now(const RecomputeInputs& Inputs, const RecomputeSettings& Settings);

// Where a recompute is. Idle: nothing started, or the result was taken. Finished: the result is
// ready to take.
enum class RecomputeStage { Idle, Preferences, Clusters, Engagement, Trending, Finished };

const char* recompute_stage_name(RecomputeStage Stage);

// One recompute spread over many calls. start() it, call step() once per update tick with a
// budget, and take() the model once finished(). Starting again while one is running drops the
// unfinished one and starts over with the new inputs.
class Recompute {
public:
	void start(std::shared_ptr<const RecomputeInputs> Inputs, const RecomputeSettings& Settings);
	// Does at most Budget units of work (see the builders) and returns how many it did. Does
	// nothing unless running().
	std::size_t step(std::size_t Budget);
	// Drops an unfinished recompute, or an untaken result.
	void cancel();
	// The finished model; afterwards the recompute is Idle. Only call when finished().
	EngagementModel take();

	RecomputeStage stage() const { return m_Stage; }
	bool running() const { return m_Stage != RecomputeStage::Idle && m_Stage != RecomputeStage::Finished; }
	bool finished() const { return m_Stage == RecomputeStage::Finished; }
	// Units done since start().
	std::size_t units_done() const { return m_UnitsDone; }

private:
	void advance();   // moves to the next stage while the current one is done

	std::shared_ptr<const RecomputeInputs> m_Inputs;
	RecomputeSettings m_Settings;
	RecomputeStage m_Stage = RecomputeStage::Idle;
	std::size_t m_UnitsDone = 0;
	// On the heap, so the builders' references into it stay valid however the Recompute moves.
	std::unique_ptr<EngagementModel> m_Model;
	std::optional<PreferenceBuilder> m_Preferences;
	std::optional<KMeansBuilder> m_Clusters;
	std::optional<EngagementBuilder> m_Engagement;
	std::optional<TrendingBuilder> m_Trending;
};

// One frame's share of a recompute, bounded by time rather than work (SCRUM-321): runs Job a chunk
// of ChunkUnits at a time while it is running and less than SliceMs has passed since the first
// look at NowMs, and always runs at least one chunk if it is running. Returns the units done.
// The clock is the caller's (milliseconds), so tests can fake it; the app passes a steady clock.
// An idle or finished recompute does nothing. Being limited by time, a slow device does less work
// per frame and takes more frames, but the result is the same as recompute_now.
std::size_t step_for(Recompute& Job, double SliceMs, std::size_t ChunkUnits, const std::function<double()>& NowMs);

// Fills each candidate's collaborative factor with User's boost from Model (apply_collaborative)
// and its recent trending score with Model's trending score for the spot (0 if it has none).
// Returns how many candidates got a collaborative boost above 0.
std::size_t apply_model(const EngagementModel& Model, const std::string& User, std::span<RankCandidate> Candidates);

// What the G5 panel shows of a model (SCRUM-321).
// User's cluster in Model, or none if the model has no engagement from them.
std::optional<std::size_t> user_cluster(const EngagementModel& Model, const std::string& User);
// "cluster N: a, b": the cluster's number and its centre's two strongest categories
// (cluster_profile), ties in Categories' order; "cluster N" for an all-zero centre, or with one
// category; empty if Cluster is out of range.
std::string cluster_label(const EngagementModel& Model, std::size_t Cluster, std::span<const std::string> Categories);
// The Count spots with the highest trending scores, highest first, ties by spot id.
std::vector<std::pair<std::string, double>> top_trending(const EngagementModel& Model, std::size_t Count);

// What cluster_label and top_trending do, on the parts they read, so the server model (SCRUM-380)
// gives the same text: Centroids is every cluster's centre, Scores any spot id -> score.
std::string centroid_label(std::span<const std::vector<double>> Centroids, std::size_t Cluster,
	std::span<const std::string> Categories);
std::vector<std::pair<std::string, double>> top_scores(const SpotWeights& Scores, std::size_t Count);

// Fingerprint of a model's clusters, trending scores and cluster engagement totals (FNV-1a), for
// logs, comparing runs, and telling whether a new model changes the boost or trending.
std::uint64_t model_hash(const EngagementModel& Model);

}
