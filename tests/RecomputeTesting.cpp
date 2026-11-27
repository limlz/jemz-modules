#include "collaborative.h"
#include "persona_clustering.h"
#include "types.h"
#include "recompute.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

// Headless tests for the background recompute (SCRUM-321). Run one case by name:
// sggw_recompute_tests <case>. Each case returns the number of failed checks, so 0 means pass.
namespace {

int check(bool Condition, const char* Message) {
	if (!Condition) {
		std::cerr << "FAIL: " << Message << std::endl;
		return 1;
	}
	return 0;
}

// Tap 1, save 2, going 2, like the clustering and collaborative tests.
const sim::ActionWeights Actions{1.0, 2.0, 2.0};
constexpr std::uint64_t Seed = 307;
constexpr int MaxIterations = 100;
constexpr std::size_t PersonaCount = 11;

// FNV-1a over raw bytes, so a hash only matches when every value matches bit for bit.
class Fingerprint {
public:
	void add(std::uint64_t Value) {
		for (int Byte = 0; Byte < 8; ++Byte) {
			m_Hash ^= (Value >> (Byte * 8)) & 0xFF;
			m_Hash *= 0x100000001B3ull;
		}
	}
	void add(double Value) { add(std::bit_cast<std::uint64_t>(Value)); }
	void add(const std::string& Value) {
		add(static_cast<std::uint64_t>(Value.size()));
		for (unsigned char Char : Value) add(static_cast<std::uint64_t>(Char));
	}
	std::uint64_t value() const { return m_Hash; }

private:
	std::uint64_t m_Hash = 0xCBF29CE484222325ull;
};

std::uint64_t vectors_hash(const sim::PreferenceVectors& Vectors) {
	Fingerprint Print;
	for (const std::string& User : Vectors.m_Users) Print.add(User);
	for (const std::vector<double>& Vector : Vectors.m_Vectors) {
		for (double Value : Vector) Print.add(Value);
	}
	return Print.value();
}

std::uint64_t clusters_hash(const sim::ClusterResult& Clusters) {
	Fingerprint Print;
	for (std::size_t Cluster : Clusters.m_Assignments) Print.add(static_cast<std::uint64_t>(Cluster));
	for (const std::vector<double>& Centre : Clusters.m_Centroids) {
		for (double Value : Centre) Print.add(Value);
	}
	Print.add(static_cast<std::uint64_t>(Clusters.m_Iterations));
	Print.add(static_cast<std::uint64_t>(Clusters.m_Converged));
	return Print.value();
}

// Unordered maps are walked in id order, so the hash doesn't depend on the hash table's layout.
std::uint64_t engagement_hash(const sim::ClusterEngagement& Engagement) {
	Fingerprint Print;
	for (std::size_t Size : Engagement.m_Sizes) Print.add(static_cast<std::uint64_t>(Size));
	for (const sim::SpotWeights& Totals : Engagement.m_Totals) {
		for (const auto& [Spot, Total] : std::map<std::string, double>(Totals.begin(), Totals.end())) {
			Print.add(Spot);
			Print.add(Total);
		}
	}
	for (double Highest : Engagement.m_Highest) Print.add(Highest);
	for (const auto& [User, Cluster] : std::map<std::string, std::size_t>(Engagement.m_ClusterOf.begin(), Engagement.m_ClusterOf.end())) {
		Print.add(User);
		Print.add(static_cast<std::uint64_t>(Cluster));
	}
	for (const auto& [User, Own] : std::map<std::string, sim::SpotWeights>(Engagement.m_Own.begin(), Engagement.m_Own.end())) {
		Print.add(User);
		for (const auto& [Spot, Weight] : std::map<std::string, double>(Own.begin(), Own.end())) {
			Print.add(Spot);
			Print.add(Weight);
		}
	}
	return Print.value();
}

// The pipeline's hashes on the synthetic data before SCRUM-321 split it into builders, from the
// one-shot functions as they were. The builders must give exactly these. Re-pinned when SCRUM-322
// regenerated the fixture (persona buzz), by running main's pre-#136 persona_clustering.cpp and
// collaborative.cpp on the new fixture; the same code gives the old values on the old fixture.
constexpr std::uint64_t ReferenceVectors = 0xa851cc5f47cc14a1ull;
constexpr std::uint64_t ReferenceClusters = 0xfd40eafe613cf576ull;
constexpr std::uint64_t ReferenceEngagement = 0xeeb7f89276dd681full;

constexpr std::int64_t Day = 24 * 60 * 60;
constexpr std::size_t NoLimit = std::numeric_limits<std::size_t>::max();

std::uint64_t trending_hash(const sim::TrendingScores& Trending) {
	Fingerprint Print;
	for (const auto& [Spot, Score] : std::map<std::string, double>(Trending.begin(), Trending.end())) {
		Print.add(Spot);
		Print.add(Score);
	}
	return Print.value();
}

bool same_model(const sim::EngagementModel& First, const sim::EngagementModel& Second) {
	return vectors_hash(First.m_Users) == vectors_hash(Second.m_Users)
		&& clusters_hash(First.m_Clusters) == clusters_hash(Second.m_Clusters)
		&& engagement_hash(First.m_Engagement) == engagement_hash(Second.m_Engagement)
		&& trending_hash(First.m_Trending) == trending_hash(Second.m_Trending);
}

sim::RecomputeSettings settings() {
	return {.m_ClusterCount = PersonaCount, .m_Seed = Seed, .m_MaxIterations = MaxIterations, .m_Actions = Actions,
		.m_TrendingWindowSeconds = 7 * Day};
}

// Runs a recompute to the end with Budget units per step. Fails the check if a step goes over.
sim::EngagementModel run_sliced(sim::Recompute& Job, std::size_t Budget, std::size_t& Steps, int& Fails) {
	Steps = 0;
	bool OverBudget = false;
	while (Job.running()) {
		OverBudget |= Job.step(Budget) > Budget;
		++Steps;
	}
	Fails += check(!OverBudget, "no step does more units than its budget");
	Fails += check(Job.finished(), "the recompute finishes");
	return Job.take();
}


sim::Interaction on_spot(const char* User, const char* Spot, sim::InteractionAction Action, std::int64_t Time) {
	return {User, sim::TargetKind::Spot, Spot, Action, Time};
}

int trending_counts_the_recent_window() {
	using sim::InteractionAction;
	constexpr std::int64_t Now = 1767225600;
	const std::vector<sim::Interaction> Records{
		on_spot("a", "busy", InteractionAction::Tap, Now),
		on_spot("b", "busy", InteractionAction::Save, Now - 10),
		on_spot("c", "quiet", InteractionAction::Tap, Now - Day),
		on_spot("d", "old", InteractionAction::Save, Now - 7 * Day),        // exactly a window back: out
		on_spot("e", "older", InteractionAction::Save, Now - 30 * Day),
		{"f", sim::TargetKind::Event, "party", InteractionAction::Going, Now + Day},   // events don't count, even newer
	};
	const sim::TrendingScores Scores = sim::recent_trending(Records, Actions, 7 * Day);
	int Fails = 0;
	Fails += check(Scores.size() == 2 && Scores.at("busy") == 1.0, "the busiest spot in the window scores 1");
	Fails += check(std::fabs(Scores.at("quiet") - 1.0 / 3.0) < 1e-12, "others score their weight over the busiest spot's (1 of 3)");
	Fails += check(!Scores.count("old") && !Scores.count("older") && !Scores.count("party"),
		"records a window or more before the newest spot record, and events, add nothing");
	Fails += check(sim::recent_trending(Records, Actions, 0).empty() && sim::recent_trending(Records, Actions, -5).empty(),
		"a window that isn't above 0 gives no trending");
	Fails += check(sim::recent_trending(Records, sim::ActionWeights{}, 7 * Day).empty(), "zero weights give no trending");
	const std::vector<sim::Interaction> FarApart{on_spot("a", "x", InteractionAction::Tap, std::numeric_limits<std::int64_t>::max()),
		on_spot("b", "y", InteractionAction::Tap, std::numeric_limits<std::int64_t>::min())};
	const sim::TrendingScores Extreme = sim::recent_trending(FarApart, Actions, 7 * Day);
	Fails += check(Extreme.size() == 1 && Extreme.count("x"), "times at the ends of the range don't overflow the window check");
	return Fails;
}

// The loaded records move so the newest is "now" (SCRUM-321), keeping every gap between them.
int shift_times_keeps_the_gaps() {
	using sim::InteractionAction;
	std::vector<sim::Interaction> Records{on_spot("a", "x", InteractionAction::Tap, 100),
		on_spot("b", "y", InteractionAction::Tap, 400), on_spot("c", "z", InteractionAction::Save, 250)};
	sim::shift_times(Records, 1000);
	int Fails = 0;
	Fails += check(Records[0].m_Time == 700 && Records[1].m_Time == 1000 && Records[2].m_Time == 850,
		"the newest record lands on the given time and the gaps stay the same");
	std::vector<sim::Interaction> None;
	sim::shift_times(None, 1000);
	Fails += check(None.empty(), "no records is fine");
	return Fails;
}

// The app's budget (data/recompute.json slice_ms and chunk_units) keeps every frame's slice small,
// so a search in the same update is answered at normal speed. ctest -L benchmark -V prints the numbers.
#ifdef NDEBUG
constexpr double SliceLimitMs = 4.0;   // a quarter of a 60 Hz frame
const char* const BuildType = "Release";
#else
constexpr double SliceLimitMs = 40.0;
const char* const BuildType = "Debug (about 10x slower, so the limit is 40 ms; the frame numbers come from Release)";
#endif

}

// A tap that changes a cluster's totals but no assignment or trending score (trending_window_days
// 0, say) must still change the model hash, or the app skips the re-rank (PR #136 review).
int model_hash_sees_a_boost_change() {
	sim::EngagementModel Model;
	Model.m_Clusters.m_Assignments = {0, 0};
	Model.m_Engagement.m_Sizes = {2};
	Model.m_Engagement.m_Totals = {{{"s1", 3.0}, {"s2", 1.0}}};
	Model.m_Engagement.m_Highest = {3.0};
	Model.m_Engagement.m_ClusterOf = {{"a", 0}, {"b", 0}};
	sim::EngagementModel Tapped = Model;
	Tapped.m_Engagement.m_Totals[0]["s2"] = 2.0;
	sim::EngagementModel Moved = Model;
	Moved.m_Engagement.m_ClusterOf["c"] = 0;
	int Fails = 0;
	Fails += check(sim::model_hash(Model) == sim::model_hash(sim::EngagementModel(Model)), "the same model, the same hash");
	Fails += check(sim::model_hash(Model) != sim::model_hash(Tapped), "a changed cluster total changes the hash");
	Fails += check(sim::model_hash(Model) != sim::model_hash(Moved), "a user joining a cluster changes the hash");
	return Fails;
}

int main(int argc, char** argv) {
	if (argc < 2) {
		std::cerr << "usage: sggw_recompute_tests <case>" << std::endl;
		return 2;
	}
	struct Case { const char* m_Name; int (*m_Run)(); };
	const Case Cases[] = {
		{"trending_counts_the_recent_window", trending_counts_the_recent_window},
		{"shift_times_keeps_the_gaps", shift_times_keeps_the_gaps},
		{"model_hash_sees_a_boost_change", model_hash_sees_a_boost_change},
	};
	for (const Case& Test : Cases) {
		if (std::strcmp(argv[1], Test.m_Name) != 0) continue;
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
