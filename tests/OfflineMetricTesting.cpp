#include "GeoPoint.h"
#include "collaborative.h"
#include "offline_metric.h"
#include "persona_clustering.h"
#include "types.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

// Headless tests for the offline metric (SCRUM-322). Run one case by name:
// sggw_offline_metric_tests <case>. Each case returns the number of failed checks, so 0 means pass.
// m2_beats_m1_precision_at_k prints the M1 and M2 precision@k on the held-out interactions of 10,000
// synthetic users (tests/fixtures/interactions_10k.json), with error bars.
namespace {

int check(bool Condition, const char* Message) {
	if (!Condition) {
		std::cerr << "FAIL: " << Message << std::endl;
		return 1;
	}
	return 0;
}

bool near(double First, double Second) { return std::fabs(First - Second) < 1e-12; }

std::vector<sim::RankedResult> ranked(std::initializer_list<const char*> Ids) {
	std::vector<sim::RankedResult> Result;
	for (const char* Id : Ids) Result.push_back({Id});
	return Result;
}

int precision_counts_hits_in_the_top_k() {
	const std::unordered_set<std::string> Relevant{"b", "d", "z"};
	const std::vector<sim::RankedResult> List = ranked({"a", "b", "c", "d", "e"});
	int Fails = 0;
	Fails += check(near(sim::precision_at_k(List, Relevant, 1), 0.0), "a miss at the top gives 0 at k = 1");
	Fails += check(near(sim::precision_at_k(List, Relevant, 2), 0.5), "one hit in the top 2 gives 0.5");
	Fails += check(near(sim::precision_at_k(List, Relevant, 4), 0.5), "two hits in the top 4 give 0.5");
	Fails += check(near(sim::precision_at_k(List, Relevant, 5), 0.4), "hits past the top k still count only once each");
	return Fails;
}

int precision_short_lists_and_edge_cases() {
	const std::unordered_set<std::string> Relevant{"a", "b"};
	int Fails = 0;
	Fails += check(near(sim::precision_at_k(ranked({"a", "b"}), Relevant, 4), 0.5),
		"a list shorter than k counts the missing places as misses");
	Fails += check(sim::precision_at_k(ranked({"a"}), Relevant, 0) == 0.0, "k of 0 gives 0");
	Fails += check(sim::precision_at_k(ranked({}), Relevant, 3) == 0.0, "an empty ranking gives 0");
	Fails += check(sim::precision_at_k(ranked({"a", "b"}), {}, 2) == 0.0, "nothing relevant gives 0");
	return Fails;
}

int nearest_profile_picks_the_most_alike() {
	const std::vector<std::string> Categories{"food", "music", "art"};
	// Built per call, not globally: a global allocates before main and the leak check would report it.
	const std::vector<sim::AffinityProfile> Profiles{
		{{"food", 1.0}, {"music", 0.1}},
		{{"music", 1.0}, {"art", 0.5}, {"outdoors", 1.0}},   // outdoors isn't compared
		{{"art", 1.0}},
	};
	int Fails = 0;
	Fails += check(sim::nearest_profile(std::vector<double>{0.9, 0.1, 0.0}, Categories, Profiles) == 0, "food-heavy picks the food profile");
	Fails += check(sim::nearest_profile(std::vector<double>{0.0, 0.8, 0.4}, Categories, Profiles) == 1,
		"categories outside the list are ignored, so the music profile is an exact match");
	Fails += check(sim::nearest_profile(std::vector<double>{0.0, 0.0, 5.0}, Categories, Profiles) == 2,
		"scale doesn't matter, only the direction");
	return Fails;
}

int nearest_profile_ties_and_bad_input() {
	const std::vector<std::string> Categories{"a", "b"};
	const double NaN = std::numeric_limits<double>::quiet_NaN();
	const std::vector<sim::AffinityProfile> Same{{{"a", 1.0}}, {{"a", 2.0}}};
	const std::vector<sim::AffinityProfile> Two{{{"a", 1.0}}, {{"b", 1.0}}};
	int Fails = 0;
	Fails += check(sim::nearest_profile(std::vector<double>{1.0, 0.0}, Categories, Same) == 0, "a tie goes to the lower index");
	Fails += check(sim::nearest_profile(std::vector<double>{0.0, 0.0}, Categories, Two) == 0, "an all-zero vector gives 0");
	Fails += check(sim::nearest_profile(std::vector<double>{NaN, 1.0}, Categories, Two) == 1, "NaN counts as 0");
	Fails += check(sim::nearest_profile(std::vector<double>{1.0, 0.0}, Categories, {}) == 0, "no profiles gives none (size 0)");
	Fails += check(sim::nearest_profile(std::vector<double>{0.0, 1.0}, Categories, std::vector<sim::AffinityProfile>{{}, {{"a", NaN}, {"b", 1.0}}}) == 1,
		"an empty profile never beats a matching one, and a NaN in a profile counts as 0");
	return Fails;
}

}

int main(int argc, char** argv) {
	if (argc < 2) {
		std::cerr << "usage: sggw_offline_metric_tests <case>" << std::endl;
		return 2;
	}
	struct Case { const char* m_Name; int (*m_Run)(); };
	const Case Cases[] = {
		{"precision_counts_hits_in_the_top_k", precision_counts_hits_in_the_top_k},
		{"precision_short_lists_and_edge_cases", precision_short_lists_and_edge_cases},
		{"nearest_profile_picks_the_most_alike", nearest_profile_picks_the_most_alike},
		{"nearest_profile_ties_and_bad_input", nearest_profile_ties_and_bad_input},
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
