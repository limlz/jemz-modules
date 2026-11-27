#pragma once

#include "persona_clustering.h"
#include "types.h"

#include <cstddef>
#include <span>
#include <string>
#include <vector>

// Exploration from adjacent learned clusters (SCRUM-320). M1 reserved some result slots for the
// personas hand-listed as adjacent in personas.json (SCRUM-220). Here "adjacent" means the learned
// clusters (SCRUM-307) whose centres are nearest the user's cluster, so the exploration feed
// (exploration.h, rank_with_exploration) works the same with clusters as with personas.
namespace sim {

// The clusters nearest to Cluster, nearest first, at most Count of them: by squared distance between
// centres, the same measure k-means uses. Cluster itself is never listed, and neither is a cluster no
// point is assigned to (its centre is only a leftover from k-means). Equal distances go to the
// lower-numbered cluster, so the same clustering always gives the same list.
// - An unknown Cluster, a Count of 0, or no other non-empty cluster gives an empty list.
// - Centre components that aren't finite numbers count as 0, as in cluster_kmeans.
// Throws std::invalid_argument if the centres don't all have the same length.
std::vector<std::size_t> nearest_clusters(const ClusterResult& Clusters, std::size_t Cluster, std::size_t Count);

// The profiles of Cluster's nearest clusters, nearest first, ready to pass to rank_with_exploration
// as the adjacent profiles. Each is what that neighbour likes more than Cluster does: its centre
// minus Cluster's, negative parts dropped, scaled so the biggest category is 1 (cluster_profile).
// Using the neighbour's whole centre instead could be dominated by the category the user's own
// cluster already likes most, so its "explore" picks would be the user's own next results.
// - A neighbour that likes no category more than Cluster does (the same centre, or a vaguer one)
//   gets its whole centre's profile, so every neighbour still gives a profile.
// - An unknown Cluster, or no neighbours, gives an empty list.
std::vector<AffinityProfile> adjacent_cluster_profiles(const ClusterResult& Clusters, std::size_t Cluster,
	std::size_t Count, std::span<const std::string> Categories);

}
