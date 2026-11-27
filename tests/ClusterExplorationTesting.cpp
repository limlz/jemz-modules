#include "cluster_exploration.h"
#include "persona_clustering.h"
#include "types.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iostream>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

// Headless tests for exploration from adjacent learned clusters (SCRUM-320). Run one case by name:
// sggw_cluster_exploration_tests <case>. Each case returns the number of failed checks, so 0 means pass.
namespace {

int check(bool Condition, const char* Message) {
	if (!Condition) {
		std::cerr << "FAIL: " << Message << std::endl;
		return 1;
	}
	return 0;
}

bool near(double First, double Second) { return std::fabs(First - Second) < 1e-9; }

const sim::ActionWeights Actions{1.0, 2.0, 2.0};

sim::ClusterResult clusters(std::vector<std::vector<double>> Centres, std::vector<std::size_t> Assignments) {
	sim::ClusterResult Result;
	Result.m_Centroids = std::move(Centres);
	Result.m_Assignments = std::move(Assignments);
	return Result;
}

// --- Cases ---

int nearest_clusters_in_order() {
	// On a line: c0 at 0, c1 at 1, c2 at 3, c3 at 1 (ties with c1), c4 at 0.5 but nobody is in it.
	const sim::ClusterResult Line = clusters({{0.0}, {1.0}, {3.0}, {1.0}, {0.5}}, {0, 1, 2, 3, 0});
	int Fails = 0;
	Fails += check(sim::nearest_clusters(Line, 0, 3) == std::vector<std::size_t>{1, 3, 2},
		"nearest first, and a tie (c1, c3) goes to the lower number; the empty c4 is skipped");
	Fails += check(sim::nearest_clusters(Line, 0, 10) == std::vector<std::size_t>{1, 3, 2}, "Count is capped at what exists");
	Fails += check(sim::nearest_clusters(Line, 1, 1) == std::vector<std::size_t>{3}, "a cluster is never its own neighbour");
	Fails += check(sim::nearest_clusters(Line, 4, 2) == std::vector<std::size_t>{0, 1},
		"an empty cluster can still ask for neighbours (c0 and c1 are equally near)");
	Fails += check(sim::nearest_clusters(Line, 0, 0).empty() && sim::nearest_clusters(Line, 9, 2).empty(),
		"a Count of 0 or an unknown cluster gives no neighbours");
	Fails += check(sim::nearest_clusters(clusters({{1.0}}, {0}), 0, 2).empty() && sim::nearest_clusters(sim::ClusterResult{}, 0, 2).empty(),
		"one cluster, or none, has no neighbours");
	return Fails;
}

int odd_centres_are_safe() {
	int Fails = 0;
	const double NaN = std::numeric_limits<double>::quiet_NaN();
	const double Inf = std::numeric_limits<double>::infinity();
	// NaN and infinity count as 0. Each case is set up so treating them as 0 changes the order:
	// c2 is NaN (really 0, distance 0 from c0), so it beats c1 at distance 4.
	const sim::ClusterResult WithNaN = clusters({{0.0}, {2.0}, {NaN}}, {0, 1, 2});
	Fails += check(sim::nearest_clusters(WithNaN, 0, 2) == std::vector<std::size_t>{2, 1}, "a NaN component counts as 0");
	// c1 is infinite (really 0, distance 0), so it beats c2 at distance 1 instead of coming last.
	const sim::ClusterResult WithInf = clusters({{0.0}, {Inf}, {1.0}}, {0, 1, 2});
	Fails += check(sim::nearest_clusters(WithInf, 0, 2) == std::vector<std::size_t>{1, 2}, "an infinite component counts as 0");
	bool Threw = false;
	try {
		sim::nearest_clusters(clusters({{0.0, 0.0}, {1.0}}, {0, 1}), 0, 1);
	} catch (const std::invalid_argument&) {
		Threw = true;
	}
	Fails += check(Threw, "centres of different lengths throw invalid_argument");
	// An assignment to a cluster that doesn't exist is ignored, not a crash.
	Fails += check(sim::nearest_clusters(clusters({{0.0}, {1.0}}, {0, 1, 7}), 0, 2) == std::vector<std::size_t>{1},
		"an out-of-range assignment is ignored");
	return Fails;
}

int profiles_are_what_neighbours_like_more() {
	const std::vector<std::string> Categories{"food_drink", "music", "outdoors"};
	// c0 likes food. Nearest: c1 (squared distance 0.98), then c2 (1.17).
	const sim::ClusterResult Three = clusters({{0.9, 0.1, 0.0}, {0.2, 0.8, 0.0}, {0.0, 0.1, 0.6}}, {0, 1, 2});
	const auto Profiles = sim::adjacent_cluster_profiles(Three, 0, 2, Categories);
	int Fails = check(sim::nearest_clusters(Three, 0, 2) == std::vector<std::size_t>{1, 2} && Profiles.size() == 2,
		"one profile per neighbour, nearest first");
	if (Profiles.size() != 2) return Fails + 1;
	// c1 minus c0 is (-0.7, +0.7, 0): music only, so food (c0's own top category) is dropped.
	Fails += check(near(Profiles[0].at("music"), 1.0) && near(Profiles[0].at("food_drink"), 0.0) && near(Profiles[0].at("outdoors"), 0.0),
		"the music neighbour is explored for music alone");
	// c2 minus c0 is (-0.9, 0, +0.6): outdoors only. Music is lower in c2 than in c0 (0.1 each), so it isn't kept.
	Fails += check(near(Profiles[1].at("outdoors"), 1.0) && near(Profiles[1].at("food_drink"), 0.0) && near(Profiles[1].at("music"), 0.0),
		"the outdoors neighbour is explored for outdoors alone");
	// Not the neighbour's whole centre, which would keep food at 0.25 (0.2 / 0.8) in the profile.
	Fails += check(!(Profiles[0] == sim::cluster_profile(Three.m_Centroids[1], Categories)), "it is not the neighbour's whole centre");
	Fails += check(sim::adjacent_cluster_profiles(Three, 5, 2, Categories).empty(), "an unknown cluster gives no profiles");
	return Fails;
}

int profiles_fall_back_to_the_whole_neighbour() {
	const std::vector<std::string> Categories{"food_drink", "music"};
	int Fails = 0;
	// The same centre: nothing is liked more, so the neighbour's whole profile is used (not all zeros).
	const sim::ClusterResult Same = clusters({{0.5, 0.5}, {0.5, 0.5}}, {0, 1});
	const auto SameProfiles = sim::adjacent_cluster_profiles(Same, 0, 1, Categories);
	Fails += check(SameProfiles.size() == 1 && SameProfiles[0] == sim::cluster_profile(Same.m_Centroids[1], Categories),
		"an identical neighbour gives its whole profile");
	// A vaguer neighbour (every category lower than c0's): the same fallback, scaled so its top is 1.
	const sim::ClusterResult Vaguer = clusters({{1.0, 0.5}, {0.5, 0.25}}, {0, 1});
	const auto VaguerProfiles = sim::adjacent_cluster_profiles(Vaguer, 0, 1, Categories);
	Fails += check(VaguerProfiles.size() == 1 && near(VaguerProfiles[0].at("food_drink"), 1.0) && near(VaguerProfiles[0].at("music"), 0.5),
		"a neighbour that likes nothing more is explored as it is");
	// Not-finite parts count as 0, as in nearest_clusters: c1's NaN music is 0, so food is what it likes more.
	const double NaN = std::numeric_limits<double>::quiet_NaN();
	const sim::ClusterResult Odd = clusters({{0.2, 0.5}, {0.9, NaN}}, {0, 1});
	const auto OddProfiles = sim::adjacent_cluster_profiles(Odd, 0, 1, Categories);
	Fails += check(OddProfiles.size() == 1 && near(OddProfiles[0].at("food_drink"), 1.0) && near(OddProfiles[0].at("music"), 0.0),
		"a NaN part counts as 0");
	return Fails;
}

}

int main(int argc, char** argv) {
	if (argc < 2) {
		std::cerr << "usage: sggw_cluster_exploration_tests <case>" << std::endl;
		return 2;
	}
	struct Case { const char* m_Name; int (*m_Run)(); };
	const Case Cases[] = {
		{"nearest_clusters_in_order", nearest_clusters_in_order},
		{"odd_centres_are_safe", odd_centres_are_safe},
		{"profiles_are_what_neighbours_like_more", profiles_are_what_neighbours_like_more},
		{"profiles_fall_back_to_the_whole_neighbour", profiles_fall_back_to_the_whole_neighbour},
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
