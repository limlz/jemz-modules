#include "offline_metric.h"

#include <algorithm>
#include <cmath>

namespace sim {

namespace {

double finite_or_zero(double Value) { return std::isfinite(Value) ? Value : 0.0; }

}

double precision_at_k(std::span<const RankedResult> Ranked, const std::unordered_set<std::string>& Relevant,
	std::size_t K) {
	if (K == 0) return 0.0;
	const std::size_t Top = std::min(K, Ranked.size());
	std::size_t Hits = 0;
	for (std::size_t Index = 0; Index < Top; ++Index) Hits += Relevant.count(Ranked[Index].m_Id);
	return static_cast<double>(Hits) / static_cast<double>(K);
}

std::size_t nearest_profile(std::span<const double> Vector, std::span<const std::string> Categories,
	std::span<const AffinityProfile> Profiles) {
	const std::size_t Count = std::min(Vector.size(), Categories.size());
	double VectorLength = 0.0;
	for (std::size_t Index = 0; Index < Count; ++Index) VectorLength += finite_or_zero(Vector[Index]) * finite_or_zero(Vector[Index]);
	VectorLength = std::sqrt(VectorLength);

	std::size_t Best = Profiles.size();
	double BestSimilarity = 0.0;
	for (std::size_t Profile = 0; Profile < Profiles.size(); ++Profile) {
		double Dot = 0.0, Length = 0.0;
		for (std::size_t Index = 0; Index < Count; ++Index) {
			const auto Found = Profiles[Profile].find(Categories[Index]);
			const double Value = Found == Profiles[Profile].end() ? 0.0 : finite_or_zero(Found->second);
			Dot += finite_or_zero(Vector[Index]) * Value;
			Length += Value * Value;
		}
		const double Similarity = VectorLength > 0.0 && Length > 0.0 ? Dot / (VectorLength * std::sqrt(Length)) : 0.0;
		// Strictly greater, so a tie keeps the lower index.
		if (Best == Profiles.size() || Similarity > BestSimilarity) {
			Best = Profile;
			BestSimilarity = Similarity;
		}
	}
	return Best;
}

}
