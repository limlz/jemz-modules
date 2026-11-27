#pragma once

#include "types.h"

#include <cstddef>
#include <span>
#include <string>
#include <unordered_set>

// Offline metric (SCRUM-322): how well a ranking predicts the spots a user went on to engage with.
// Measured on the held-out interactions, to compare the M1 ranking (hand personas) with the M2
// ranking (learned clusters + collaborative boost). Plain inputs like the rest of sim/.
namespace sim {

// Share of the top K results that are in Relevant: hits / K. A ranking shorter than K counts the
// missing places as misses, so a short list never scores higher for being short. K of 0 gives 0.
double precision_at_k(std::span<const RankedResult> Ranked, const std::unordered_set<std::string>& Relevant,
	std::size_t K);

// Which profile is most like Vector (cosine similarity), where Vector[i] is the liking for
// Categories[i]. Only Categories are compared: a profile's other categories are ignored, and a
// category it doesn't list counts as 0. Ties go to the lower index. A value that isn't a finite
// number counts as 0, so an all-zero Vector gives 0. No profiles gives Profiles.size() (none).
// Used to give each user the hand persona their logged behaviour is closest to.
std::size_t nearest_profile(std::span<const double> Vector, std::span<const std::string> Categories,
	std::span<const AffinityProfile> Profiles);

}
