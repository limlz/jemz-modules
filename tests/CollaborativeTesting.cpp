#include "collaborative.h"
#include "persona_clustering.h"
#include "types.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <limits>
#include <map>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

// Headless tests for the collaborative boost (SCRUM-308). Run one case by name:
// sggw_collaborative_tests <case>. Each case returns the number of failed checks, so 0 means pass.
namespace {

int check(bool Condition, const char* Message) {
	if (!Condition) {
		std::cerr << "FAIL: " << Message << std::endl;
		return 1;
	}
	return 0;
}

bool near(double First, double Second) { return std::fabs(First - Second) < 1e-9; }

// Tap 1, save 2, going 2, like the clustering tests.
const sim::ActionWeights Actions{1.0, 2.0, 2.0};

// Built per call, not a global: a global map allocates before main and the leak check would report it.
sim::AffinityProfile foodie() { return {{"food_drink", 1.0}, {"music", 0.3}}; }

sim::Interaction on_spot(const std::string& User, const std::string& Spot, sim::InteractionAction Action) {
	return {User, sim::TargetKind::Spot, Spot, Action, 0};
}

double score_of(const sim::SpotWeights& Scores, const std::string& Spot) {
	const auto Found = Scores.find(Spot);
	return Found == Scores.end() ? 0.0 : Found->second;
}

// u1 and u2 share cluster 0; u3 is alone in cluster 1.
sim::PreferenceVectors three_users() { return {{"u1", "u2", "u3"}, {{1.0}, {1.0}, {0.0}}}; }
sim::ClusterResult clusters_of(std::vector<std::size_t> Assignments, std::size_t Count) {
	sim::ClusterResult Result;
	Result.m_Assignments = std::move(Assignments);
	Result.m_Centroids.assign(Count, {0.0});
	return Result;
}
std::vector<sim::Interaction> three_users_records() {
	return {
		on_spot("u1", "a", sim::InteractionAction::Tap),
		on_spot("u1", "a", sim::InteractionAction::Save),   // u1's strongest on a: save (2)
		on_spot("u2", "a", sim::InteractionAction::Tap),
		on_spot("u2", "a", sim::InteractionAction::Tap),    // a second tap still counts once
		on_spot("u2", "b", sim::InteractionAction::Tap),
		on_spot("u3", "a", sim::InteractionAction::Save),
		{"u2", sim::TargetKind::Event, "e1", sim::InteractionAction::Going, 0},   // events aren't ranked
		on_spot("stranger", "a", sim::InteractionAction::Save),                  // not clustered
	};
}

// Candidates that differ only in id and collaborative score, so the boost alone decides.
std::vector<sim::RankCandidate> twins(double BoostForB) {
	std::vector<sim::RankCandidate> Spots{{"a", 500.0, 4.0, 50, {"food_drink"}}, {"b", 500.0, 4.0, 50, {"food_drink"}}};
	Spots[1].m_Collaborative = BoostForB;
	return Spots;
}

// Small deterministic generator (no <random>, so every platform gets the same cases).
struct Lcg {
	std::uint64_t m_State;
	std::uint64_t next() { m_State = m_State * 6364136223846793005ull + 1442695040888963407ull; return m_State >> 33; }
	std::size_t below(std::size_t Limit) { return Limit ? static_cast<std::size_t>(next() % Limit) : 0; }
	double unit() { return static_cast<double>(next() % 1000001) / 1000000.0; }
};

std::vector<sim::RankCandidate> random_spots(Lcg& Random, std::size_t Count) {
	std::vector<sim::RankCandidate> Spots;
	for (std::size_t Index = 0; Index < Count; ++Index) {
		sim::RankCandidate Spot{"s" + std::to_string(Index), Random.unit() * 4000.0, Random.unit() * 5.0,
			static_cast<int>(Random.below(60)), {Random.below(2) ? "music" : "food_drink"}};
		Spot.m_Collaborative = Random.unit();
		Spots.push_back(Spot);
	}
	return Spots;
}

// The boost computed straight from its definition, to check the real code against.
double reference_score(const std::vector<sim::Interaction>& Records, const std::map<std::string, std::size_t>& ClusterOf,
	const sim::ActionWeights& Weights, const std::string& User, const std::string& Spot) {
	auto weight = [&](sim::InteractionAction Action) {
		const double Value = Action == sim::InteractionAction::Save ? Weights.m_Save
			: Action == sim::InteractionAction::Going ? Weights.m_Going : Weights.m_Tap;
		return std::isfinite(Value) && Value > 0.0 ? Value : 0.0;
	};
	const auto Member = ClusterOf.find(User);
	if (Member == ClusterOf.end()) return 0.0;
	std::map<std::string, std::map<std::string, double>> Best;   // member -> spot -> strongest
	std::size_t Size = 0;
	for (const auto& [Other, Cluster] : ClusterOf) Size += Cluster == Member->second ? 1 : 0;
	for (const sim::Interaction& Entry : Records) {
		const auto It = ClusterOf.find(Entry.m_User);
		if (Entry.m_Kind != sim::TargetKind::Spot || It == ClusterOf.end() || It->second != Member->second) continue;
		const double W = weight(Entry.m_Action);
		if (W > 0.0) Best[Entry.m_User][Entry.m_Target] = std::max(Best[Entry.m_User][Entry.m_Target], W);
	}
	std::map<std::string, double> Totals;
	for (const auto& [Other, Spots] : Best) for (const auto& [Target, W] : Spots) Totals[Target] += W;
	double Highest = 0.0;
	for (const auto& [Target, Total] : Totals) Highest = std::max(Highest, Total);
	if (Size < 2 || Highest <= 0.0) return 0.0;
	double Others = 0.0;
	for (const auto& [Other, Spots] : Best) if (Other != User && Spots.count(Spot)) Others += Spots.at(Spot);
	return std::clamp(Others / Highest, 0.0, 1.0);
}

// --- Cases ---

int scores_leave_the_user_out() {
	const std::vector<sim::Interaction> Records = three_users_records();
	const sim::ClusterEngagement Engagement = sim::cluster_engagement(Records, three_users(), clusters_of({0, 0, 1}, 2), Actions);
	const sim::SpotWeights U1 = sim::collaborative_scores(Engagement, "u1");
	int Fails = 0;
	// Cluster 0's top spot is a (3). a: (3 - u1's own 2) / 3. b: (1 - 0) / 3.
	Fails += check(U1.size() == 2 && near(U1.at("a"), 1.0 / 3.0) && near(U1.at("b"), 1.0 / 3.0),
		"u1's boost counts only u2, relative to the cluster's most-engaged spot");
	const sim::SpotWeights U2 = sim::collaborative_scores(Engagement, "u2");
	Fails += check(U2.size() == 1 && near(U2.at("a"), 2.0 / 3.0),
		"u2's boost: a from u1's save (2 of 3); b only u2 engaged with, so it isn't boosted");
	Fails += check(sim::collaborative_scores(Engagement, "u3").empty(), "a user alone in a cluster gets no boost");
	Fails += check(sim::collaborative_scores(Engagement, "stranger").empty(), "a user who wasn't clustered gets no boost");
	const double NaN = std::numeric_limits<double>::quiet_NaN();
	const sim::ClusterEngagement Bad = sim::cluster_engagement(Records, three_users(), clusters_of({0, 0, 1}, 2), {NaN, -1.0, NaN});
	Fails += check(Bad.m_Totals[0].empty() && sim::collaborative_scores(Bad, "u1").empty(),
		"weights that are NaN or below 0 count as 0, so nothing is boosted");
	const sim::ClusterEngagement None = sim::cluster_engagement({}, three_users(), clusters_of({0, 0, 1}, 2), Actions);
	Fails += check(None.m_Sizes == std::vector<std::size_t>{2, 1} && sim::collaborative_scores(None, "u1").empty(),
		"no interactions: clusters still have members, nobody is boosted");
	return Fails;
}

int odd_cluster_input_is_safe() {
	const std::vector<sim::Interaction> Records = three_users_records();
	int Fails = 0;
	// u1 listed twice: counted once, in its first cluster.
	const sim::PreferenceVectors Twice{{"u1", "u2", "u1"}, {{1.0}, {1.0}, {1.0}}};
	const sim::ClusterEngagement Dup = sim::cluster_engagement(Records, Twice, clusters_of({0, 0, 1}, 2), Actions);
	Fails += check(Dup.m_Sizes == std::vector<std::size_t>{2, 0} && Dup.m_ClusterOf.at("u1") == 0,
		"a user listed twice counts once, in the first listing's cluster");
	// An assignment to a cluster that doesn't exist is ignored.
	const sim::ClusterEngagement OutOfRange = sim::cluster_engagement(Records, three_users(), clusters_of({0, 9, 0}, 1), Actions);
	Fails += check(OutOfRange.m_Sizes == std::vector<std::size_t>{2} && OutOfRange.m_ClusterOf.count("u2") == 0,
		"an assignment to a missing cluster is ignored");
	// Fewer assignments than users, and no clusters at all.
	const sim::ClusterEngagement Short = sim::cluster_engagement(Records, three_users(), clusters_of({0}, 1), Actions);
	Fails += check(Short.m_Sizes == std::vector<std::size_t>{1} && Short.m_ClusterOf.size() == 1, "users without an assignment are left out");
	const sim::ClusterEngagement Empty = sim::cluster_engagement(Records, three_users(), sim::ClusterResult{}, Actions);
	Fails += check(Empty.m_Sizes.empty() && sim::collaborative_scores(Empty, "u1").empty(), "no clusters gives no boost");
	return Fails;
}

int random_inputs_match_the_definition() {
	Lcg Random{2026};
	const double NaN = std::numeric_limits<double>::quiet_NaN();
	int Fails = 0;
	std::size_t Checked = 0;
	for (int Round = 0; Round < 2000 && Fails == 0; ++Round) {
		// Random users (some listed twice), clusters (some empty), and records with unknown users,
		// events, every action, and sometimes weights that are 0, negative or NaN.
		const std::size_t UserCount = Random.below(12), ClusterCount = Random.below(5), SpotCount = 1 + Random.below(8);
		sim::PreferenceVectors Users;
		sim::ClusterResult Clusters = clusters_of({}, ClusterCount);
		for (std::size_t Index = 0; Index < UserCount; ++Index) {
			Users.m_Users.push_back("u" + std::to_string(Random.below(UserCount + 1)));
			Users.m_Vectors.push_back({0.0});
			Clusters.m_Assignments.push_back(Random.below(ClusterCount + 1));   // sometimes out of range
		}
		const double Pick[] = {1.0, 2.0, 0.5, 0.0, -1.0, NaN};
		const sim::ActionWeights Weights{Pick[Random.below(6)], Pick[Random.below(6)], Pick[Random.below(6)]};
		std::vector<sim::Interaction> Records;
		for (std::size_t Index = Random.below(40); Index > 0; --Index) {
			Records.push_back({"u" + std::to_string(Random.below(UserCount + 2)),
				Random.below(5) ? sim::TargetKind::Spot : sim::TargetKind::Event, "s" + std::to_string(Random.below(SpotCount)),
				static_cast<sim::InteractionAction>(Random.below(3)), 0});
		}

		const sim::ClusterEngagement Engagement = sim::cluster_engagement(Records, Users, Clusters, Weights);
		std::map<std::string, std::size_t> ClusterOf;   // what the definition says: first listing wins
		for (std::size_t Index = 0; Index < UserCount; ++Index)
			if (Clusters.m_Assignments[Index] < ClusterCount) ClusterOf.emplace(Users.m_Users[Index], Clusters.m_Assignments[Index]);

		for (std::size_t Index = 0; Index < UserCount + 2 && Fails == 0; ++Index) {
			const std::string User = "u" + std::to_string(Index);
			const sim::SpotWeights Scores = sim::collaborative_scores(Engagement, User);
			std::vector<sim::RankCandidate> Candidates;
			for (std::size_t Spot = 0; Spot < SpotCount; ++Spot) Candidates.push_back({"s" + std::to_string(Spot), 100.0, 3.0, 1, {}});
			sim::apply_collaborative(Engagement, User, Candidates);
			for (std::size_t Spot = 0; Spot < SpotCount; ++Spot) {
				const std::string Id = "s" + std::to_string(Spot);
				const double Got = score_of(Scores, Id), Want = reference_score(Records, ClusterOf, Weights, User, Id);
				++Checked;
				if (!(Got >= 0.0 && Got <= 1.0) || std::fabs(Got - Want) > 1e-12 || Candidates[Spot].m_Collaborative != Got) {
					std::cerr << "round " << Round << ", " << User << " on " << Id << ": got " << Got << ", want " << Want << std::endl;
					Fails += check(false, "every random case matches the definition, stays in 0-1, and apply_collaborative agrees");
					break;
				}
			}
		}
	}
	std::cout << Checked << " user/spot scores checked against the definition" << std::endl;
	return Fails;
}

}

int main(int argc, char** argv) {
	if (argc < 2) {
		std::cerr << "usage: sggw_collaborative_tests <case>" << std::endl;
		return 2;
	}
	struct Case { const char* m_Name; int (*m_Run)(); };
	const Case Cases[] = {
		{"scores_leave_the_user_out", scores_leave_the_user_out},
		{"odd_cluster_input_is_safe", odd_cluster_input_is_safe},
		{"random_inputs_match_the_definition", random_inputs_match_the_definition},
	};
	for (const Case& Test : Cases) {
		if (std::strcmp(argv[1], Test.m_Name) != 0) continue;
		// A thrown error (e.g. a fixture in the wrong format) fails the case with its message.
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
