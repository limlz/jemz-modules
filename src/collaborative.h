#pragma once

#include "persona_clustering.h"
#include "types.h"

#include <cstddef>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

// Collaborative boost (SCRUM-308): a spot ranks higher when people in the user's cluster
// (SCRUM-307) engaged with it. The score is the ranker's fourth factor, RankCandidate's
// m_Collaborative, weighted by the weight set's "collaborative" weight (0 gives the M1 ranking).
// Plain inputs like the rest of sim/: the caller supplies the interactions and the weights.
namespace sim {

// Spot id -> the weight of the strongest action there (a save outweighs a tap).
using SpotWeights = std::unordered_map<std::string, double>;

// Per cluster, how much its members engaged with each spot. Each member counts once per spot,
// with the weight of their strongest action there. Each member's own part is kept too, so a
// user's boost can leave it out.
struct ClusterEngagement {
	std::vector<std::size_t> m_Sizes;                         // members per cluster
	std::vector<SpotWeights> m_Totals;                        // per cluster: spot id -> summed weight
	std::vector<double> m_Highest;                            // per cluster: its most-engaged spot's total
	std::unordered_map<std::string, std::size_t> m_ClusterOf; // user id -> cluster
	std::unordered_map<std::string, SpotWeights> m_Own;       // user id -> that user's part of the totals
};

// Adds up the members' engagement for every cluster in Clusters. Users and Clusters are the
// output of preference_vectors and cluster_kmeans for the same users.
// - Only spot records count: the ranker ranks spots. Event records are skipped.
// - Records from a user who isn't in Users, or with an action whose weight isn't above 0, add nothing.
// - A user listed twice in Users counts once, in the first listing's cluster. An assignment to a
//   cluster that doesn't exist is ignored.
ClusterEngagement cluster_engagement(std::span<const Interaction> Interactions, const PreferenceVectors& Users,
	const ClusterResult& Clusters, const ActionWeights& Weights);

// Builds cluster_engagement a slice at a time (SCRUM-321), like PreferenceBuilder: step(Budget)
// does at most Budget units (one user, interaction, or entry of a user's or cluster's spot
// weights) and returns how many it did. The
// one-shot function runs one to the end, so the result is the same whatever the slices. Keeps
// references to its inputs, which must outlive it.
class EngagementBuilder {
public:
	EngagementBuilder(std::span<const Interaction> Interactions, const PreferenceVectors& Users,
		const ClusterResult& Clusters, const ActionWeights& Weights);
	std::size_t step(std::size_t Budget);
	bool done() const { return m_Phase == Phase::Done; }
	ClusterEngagement take() { return std::move(m_Result); }

private:
	// Members: each user's cluster. Own: each user's strongest action per spot. Sum: each user's
	// part added to their cluster's totals, in user id order. Highest: each cluster's top spot.
	enum class Phase { Members, Own, Sum, Highest, Done };

	std::size_t pass_size() const;
	void visit(std::size_t Index);            // Members and Own: one user or interaction
	const SpotWeights& inner_map() const;     // Sum and Highest: the map being walked
	void visit_entry();                       // Sum and Highest: one entry of it
	void finish_pass();

	std::span<const Interaction> m_Interactions;
	const PreferenceVectors* m_Users;
	const ClusterResult* m_Clusters;
	ActionWeights m_Weights;
	std::size_t m_MemberCount = 0;
	Phase m_Phase = Phase::Members;
	std::size_t m_Next = 0;
	bool m_InMap = false;                     // whether m_Entry points into inner_map()
	SpotWeights::const_iterator m_Entry;
	std::vector<std::pair<std::size_t, const SpotWeights*>> m_Sorted;   // m_Own by user id, with each user's cluster
	ClusterEngagement m_Result;
};

// The boost for User: spot id -> 0 to 1, how much the user's cluster-mates engaged with the spot,
// relative to the cluster's most-engaged spot (which scores 1). Relative to the top spot rather
// than to the cluster's size, because members engage with thousands of different spots: on the
// SCRUM-296 data even a cluster's favourite is liked by only ~5 of ~90 members, so a share of
// members would leave every score near 0 and the boost would barely move a ranking.
// The user's own part is taken out, so a spot is boosted for what others did, not for what the
// user already did. Spots no cluster-mate engaged with are left out (score 0).
// A user who wasn't clustered, or is alone in their cluster, gets no scores.
SpotWeights collaborative_scores(const ClusterEngagement& Engagement, const std::string& User);

// Sets each candidate's m_Collaborative to User's boost for that spot (by m_Id), the same value
// collaborative_scores gives, and 0 for spots no cluster-mate engaged with. The candidates can then
// go straight to rank() or a Ranker. Only the candidates are looked up, not every spot the cluster
// engaged with. Returns how many candidates got a boost above 0.
std::size_t apply_collaborative(const ClusterEngagement& Engagement, const std::string& User,
	std::span<RankCandidate> Candidates);

// The boost formula itself, for one spot: what the user's cluster-mates gave it (Total minus the
// user's own OwnPart) over the cluster's top spot total Highest, from 0 to 1. 0 when only the user
// engaged with it or Highest isn't above 0. collaborative_scores, apply_collaborative and the
// server model's boost (SCRUM-380) all use it, so they always agree.
double collaborative_boost(double Total, double OwnPart, double Highest);

// The weight one action counts for, from Weights: 0 for one that isn't a finite number above 0.
double action_weight(InteractionAction Action, const ActionWeights& Weights);

}
