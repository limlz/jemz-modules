#include "cluster_exploration.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace sim {

namespace {

double clean(double Value) { return std::isfinite(Value) ? Value : 0.0; }

double squared_distance(const std::vector<double>& First, const std::vector<double>& Second) {
	double Sum = 0.0;
	for (std::size_t Index = 0; Index < First.size(); ++Index) {
		const double Difference = clean(First[Index]) - clean(Second[Index]);
		Sum += Difference * Difference;
	}
	return Sum;
}

}

std::vector<std::size_t> nearest_clusters(const ClusterResult& Clusters, std::size_t Cluster, std::size_t Count) {
	const std::vector<std::vector<double>>& Centres = Clusters.m_Centroids;
	for (const std::vector<double>& Centre : Centres) {
		if (Centre.size() != Centres[0].size()) throw std::invalid_argument("nearest_clusters: centres differ in length");
	}
	if (Cluster >= Centres.size() || Count == 0) return {};

	// A cluster with no assigned point only has a leftover centre, so it is never a neighbour.
	std::vector<bool> HasMembers(Centres.size(), false);
	for (std::size_t Assigned : Clusters.m_Assignments) {
		if (Assigned < Centres.size()) HasMembers[Assigned] = true;
	}

	std::vector<std::pair<double, std::size_t>> Others;   // (distance, cluster)
	for (std::size_t Other = 0; Other < Centres.size(); ++Other) {
		if (Other == Cluster || !HasMembers[Other]) continue;
		Others.push_back({squared_distance(Centres[Cluster], Centres[Other]), Other});
	}
	// Sorting the pairs puts equal distances in cluster order.
	std::sort(Others.begin(), Others.end());
	std::vector<std::size_t> Nearest;
	for (std::size_t Index = 0; Index < Others.size() && Nearest.size() < Count; ++Index) Nearest.push_back(Others[Index].second);
	return Nearest;
}

std::vector<AffinityProfile> adjacent_cluster_profiles(const ClusterResult& Clusters, std::size_t Cluster,
	std::size_t Count, std::span<const std::string> Categories) {
	std::vector<AffinityProfile> Profiles;
	for (std::size_t Other : nearest_clusters(Clusters, Cluster, Count)) {
		const std::vector<double>& Own = Clusters.m_Centroids[Cluster];
		const std::vector<double>& Theirs = Clusters.m_Centroids[Other];
		// What the neighbour likes more than the user's cluster does. cluster_profile drops the
		// negative parts and scales the biggest to 1.
		std::vector<double> More(Theirs.size());
		bool LikesSomethingMore = false;
		for (std::size_t Index = 0; Index < Theirs.size(); ++Index) {
			More[Index] = clean(Theirs[Index]) - clean(Own[Index]);
			if (More[Index] > 0.0) LikesSomethingMore = true;
		}
		// A neighbour that likes nothing more (the same centre, or a vaguer one) is explored as it is.
		Profiles.push_back(cluster_profile(LikesSomethingMore ? More : Theirs, Categories));
	}
	return Profiles;
}

}
