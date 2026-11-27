#include "persona_clustering.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace sim {

namespace {

constexpr std::size_t NoCluster = std::numeric_limits<std::size_t>::max();
constexpr std::size_t NoLimit = std::numeric_limits<std::size_t>::max();

// SplitMix64: small, fast and the same on every compiler, unlike <random>'s distributions.
std::uint64_t next_random(std::uint64_t& State) {
	std::uint64_t Value = (State += 0x9E3779B97F4A7C15ull);
	Value = (Value ^ (Value >> 30)) * 0xBF58476D1CE4E5B9ull;
	Value = (Value ^ (Value >> 27)) * 0x94D049BB133111EBull;
	return Value ^ (Value >> 31);
}

// In [0, 1).
double next_unit(std::uint64_t& State) { return static_cast<double>(next_random(State) >> 11) * 0x1.0p-53; }

double clean(double Value) { return std::isfinite(Value) ? Value : 0.0; }

double clean_weight(double Value) { return std::isfinite(Value) && Value > 0.0 ? Value : 0.0; }

double squared_distance(std::span<const double> First, std::span<const double> Second) {
	double Sum = 0.0;
	for (std::size_t Index = 0; Index < First.size(); ++Index) {
		const double Difference = First[Index] - Second[Index];
		Sum += Difference * Difference;
	}
	return Sum;
}

// The nearest centre to Point (lower number wins a tie).
std::size_t nearest_centre(std::span<const double> Point, std::span<const std::vector<double>> Centres) {
	std::size_t Best = 0;
	double BestDistance = squared_distance(Point, Centres[0]);
	for (std::size_t Cluster = 1; Cluster < Centres.size(); ++Cluster) {
		const double Distance = squared_distance(Point, Centres[Cluster]);
		if (Distance < BestDistance) {
			Best = Cluster;
			BestDistance = Distance;
		}
	}
	return Best;
}

// Renumbers clusters in the order their first point appears; empty clusters go last.
void renumber(ClusterResult& Result) {
	const std::size_t Count = Result.m_Centroids.size();
	std::vector<std::size_t> NewNumber(Count, NoCluster);
	std::size_t Next = 0;
	for (std::size_t Cluster : Result.m_Assignments) {
		if (NewNumber[Cluster] == NoCluster) NewNumber[Cluster] = Next++;
	}
	for (std::size_t Cluster = 0; Cluster < Count; ++Cluster) {
		if (NewNumber[Cluster] == NoCluster) NewNumber[Cluster] = Next++;
	}
	std::vector<std::vector<double>> Centroids(Count);
	for (std::size_t Cluster = 0; Cluster < Count; ++Cluster) {
		Centroids[NewNumber[Cluster]] = std::move(Result.m_Centroids[Cluster]);
	}
	Result.m_Centroids = std::move(Centroids);
	for (std::size_t& Cluster : Result.m_Assignments) Cluster = NewNumber[Cluster];
}

void check_lengths(std::span<const std::vector<double>> Points) {
	for (const std::vector<double>& Point : Points) {
		if (Point.size() != Points[0].size()) throw std::invalid_argument("cluster_kmeans: points differ in length");
	}
}

}

PreferenceBuilder::PreferenceBuilder(std::span<const Interaction> Interactions, const CategoryLookup& Spots,
	const CategoryLookup& Events, std::span<const std::string> Categories, const ActionWeights& Weights)
	: m_Interactions(Interactions), m_Spots(&Spots), m_Events(&Events), m_CategoryCount(Categories.size()),
	  m_Weights{clean_weight(Weights.m_Tap), clean_weight(Weights.m_Save), clean_weight(Weights.m_Going)} {
	for (std::size_t Index = 0; Index < Categories.size(); ++Index) m_CategoryIndex.emplace(Categories[Index], Index);
}

// An interaction adds its action's weight, split evenly over its target's categories.
void PreferenceBuilder::add(const Interaction& Entry) {
	std::vector<double>& Vector = m_Totals.try_emplace(Entry.m_User, m_CategoryCount, 0.0).first->second;
	const bool IsEvent = Entry.m_Kind == TargetKind::Event;
	if (Entry.m_Action == InteractionAction::Going && !IsEvent) return;
	const CategoryLookup& Lookup = IsEvent ? *m_Events : *m_Spots;
	const auto Target = Lookup.find(Entry.m_Target);
	if (Target == Lookup.end()) return;
	m_Matched.clear();
	for (const std::string& Category : Target->second) {
		const auto Found = m_CategoryIndex.find(Category);
		if (Found != m_CategoryIndex.end()) m_Matched.push_back(Found->second);
	}
	if (m_Matched.empty()) return;
	const double Weight = Entry.m_Action == InteractionAction::Save ? m_Weights.m_Save
		: Entry.m_Action == InteractionAction::Going ? m_Weights.m_Going : m_Weights.m_Tap;
	const double Share = Weight / static_cast<double>(m_Matched.size());
	for (std::size_t Index : m_Matched) Vector[Index] += Share;
}

std::size_t PreferenceBuilder::step(std::size_t Budget) {
	std::size_t Used = 0;
	while (!m_Done) {
		if (m_Adding && m_Next == m_Interactions.size()) {
			m_Adding = false;
			m_User = m_Totals.begin();
			continue;
		}
		if (!m_Adding && m_User == m_Totals.end()) {
			m_Done = true;
			break;
		}
		if (Used == Budget) break;
		++Used;
		if (m_Adding) {
			add(m_Interactions[m_Next++]);
			continue;
		}
		// Scaled to length 1, so how active a user is doesn't matter, only what they like.
		std::vector<double>& Vector = m_User->second;
		double Length = 0.0;
		for (double Value : Vector) Length += Value * Value;
		Length = std::sqrt(Length);
		if (Length > 0.0) {
			for (double& Value : Vector) Value /= Length;
		}
		m_Result.m_Users.push_back(m_User->first);
		m_Result.m_Vectors.push_back(std::move(Vector));
		++m_User;
	}
	return Used;
}

PreferenceVectors preference_vectors(std::span<const Interaction> Interactions, const CategoryLookup& Spots,
	const CategoryLookup& Events, std::span<const std::string> Categories, const ActionWeights& Weights) {
	PreferenceBuilder Builder(Interactions, Spots, Events, Categories, Weights);
	Builder.step(NoLimit);
	return Builder.take();
}

KMeansBuilder::KMeansBuilder(std::span<const std::vector<double>> Points, std::size_t Count, std::uint64_t Seed,
	int MaxIterations)
	: KMeansBuilder(Count == 0 ? std::vector<std::vector<double>>() : std::vector<std::vector<double>>(Points.begin(), Points.end()),
		Count, Seed, MaxIterations) {}

KMeansBuilder::KMeansBuilder(std::vector<std::vector<double>>&& Points, std::size_t Count, std::uint64_t Seed,
	int MaxIterations)
	: m_Points(std::move(Points)), m_Random(Seed), m_Limit(std::max(1, MaxIterations)) {
	if (m_Points.empty() || Count == 0) {   // Done, with an empty result (lengths unchecked, as before)
		m_Points = {};
		return;
	}
	check_lengths(m_Points);
	m_Count = std::min(Count, m_Points.size());
	begin(Phase::Clean);
}

void KMeansBuilder::begin(Phase Next) {
	m_Phase = Next;
	m_Next = 0;
	m_Changed = false;
}

void KMeansBuilder::add_centre(std::size_t Pick) {
	m_Used[Pick] = true;
	m_Result.m_Centroids.push_back(m_Points[Pick]);
	m_Total = 0.0;
	begin(Phase::StartDistances);
}

// One point's share of the current pass.
void KMeansBuilder::visit(std::size_t Index) {
	std::vector<double>& Point = m_Points[Index];
	switch (m_Phase) {
	case Phase::Clean:
		for (double& Value : Point) Value = clean(Value);
		break;
	case Phase::StartDistances:
		m_Nearest[Index] = std::min(m_Nearest[Index], squared_distance(Point, m_Result.m_Centroids.back()));
		m_Total += m_Nearest[Index];
		break;
	case Phase::StartPick:
		// A point is picked with chance proportional to its squared distance from the nearest centre.
		if (m_Nearest[Index] <= 0.0) break;
		m_Pick = Index;   // keeps the last candidate if rounding leaves Target above 0
		m_Target -= m_Nearest[Index];
		if (m_Target < 0.0) m_Next = m_Points.size();   // picked: the pass ends here
		break;
	case Phase::Assign:
	case Phase::FinalAssign: {
		const std::size_t Best = nearest_centre(Point, m_Result.m_Centroids);
		if (m_Result.m_Assignments[Index] != Best) {
			m_Result.m_Assignments[Index] = Best;
			m_Changed = true;
		}
		break;
	}
	case Phase::Move: {
		const std::size_t Cluster = m_Result.m_Assignments[Index];
		++m_Sizes[Cluster];
		for (std::size_t Dimension = 0; Dimension < Point.size(); ++Dimension) m_Sums[Cluster][Dimension] += Point[Dimension];
		break;
	}
	case Phase::Done:
		break;
	}
}

// What follows the last point of a pass.
void KMeansBuilder::finish_pass() {
	const std::size_t PointCount = m_Points.size();
	switch (m_Phase) {
	case Phase::Clean:
		// k-means++: the first centre is a random point.
		m_Used.assign(PointCount, false);
		m_Nearest.assign(PointCount, std::numeric_limits<double>::infinity());
		add_centre(std::min(PointCount - 1, static_cast<std::size_t>(next_unit(m_Random) * static_cast<double>(PointCount))));
		break;
	case Phase::StartDistances:
		if (m_Result.m_Centroids.size() == m_Count) {
			m_Result.m_Assignments.assign(PointCount, NoCluster);
			m_Iteration = 0;
			begin(Phase::Assign);
			break;
		}
		m_Pick = NoCluster;
		if (m_Total > 0.0) {
			m_Target = next_unit(m_Random) * m_Total;
			begin(Phase::StartPick);
			break;
		}
		[[fallthrough]];
	case Phase::StartPick:
		// When every point already sits on a centre (duplicates), the lowest-numbered unused point is taken.
		if (m_Pick == NoCluster) m_Pick = static_cast<std::size_t>(std::find(m_Used.begin(), m_Used.end(), false) - m_Used.begin());
		add_centre(m_Pick);
		break;
	case Phase::Assign:
		m_Result.m_Iterations = m_Iteration + 1;
		if (!m_Changed) {
			m_Result.m_Converged = true;
			renumber(m_Result);
			m_Phase = Phase::Done;
			break;
		}
		m_Sums.assign(m_Count, std::vector<double>(m_Points[0].size(), 0.0));
		m_Sizes.assign(m_Count, 0);
		begin(Phase::Move);
		break;
	case Phase::Move:
		// Each centre moves to the mean of its points. An empty cluster keeps its centre.
		for (std::size_t Cluster = 0; Cluster < m_Count; ++Cluster) {
			if (m_Sizes[Cluster] == 0) continue;
			for (std::size_t Dimension = 0; Dimension < m_Sums[Cluster].size(); ++Dimension) {
				m_Result.m_Centroids[Cluster][Dimension] = m_Sums[Cluster][Dimension] / static_cast<double>(m_Sizes[Cluster]);
			}
		}
		// Stopped early: put the points with the centres they would move to next.
		begin(++m_Iteration < m_Limit ? Phase::Assign : Phase::FinalAssign);
		break;
	case Phase::FinalAssign:
		renumber(m_Result);
		m_Phase = Phase::Done;
		break;
	case Phase::Done:
		break;
	}
	if (m_Phase == Phase::Done) {
		// Free the working memory now: the builder may be kept until the result is taken.
		m_Points = {};
		m_Used = {};
		m_Nearest = {};
		m_Sums = {};
		m_Sizes = {};
	}
}

std::size_t KMeansBuilder::step(std::size_t Budget) {
	std::size_t Used = 0;
	while (m_Phase != Phase::Done) {
		if (m_Next >= m_Points.size()) {
			finish_pass();
			continue;
		}
		if (Used == Budget) break;
		++Used;
		visit(m_Next++);
	}
	return Used;
}

ClusterResult cluster_kmeans(std::span<const std::vector<double>> Points, std::size_t Count,
	std::uint64_t Seed, int MaxIterations) {
	KMeansBuilder Builder(Points, Count, Seed, MaxIterations);
	Builder.step(NoLimit);
	return Builder.take();
}

AffinityProfile cluster_profile(std::span<const double> Centroid, std::span<const std::string> Categories) {
	const std::size_t Size = std::min(Centroid.size(), Categories.size());
	double Top = 0.0;
	for (std::size_t Index = 0; Index < Size; ++Index) Top = std::max(Top, clean(Centroid[Index]));
	AffinityProfile Profile;
	for (std::size_t Index = 0; Index < Size; ++Index) {
		const double Value = clean(Centroid[Index]);
		Profile[Categories[Index]] = Top > 0.0 ? std::max(0.0, Value) / Top : 0.0;
	}
	return Profile;
}

std::uint64_t clustering_hash(const ClusterResult& Result) {
	std::uint64_t Hash = 0xCBF29CE484222325ull;
	for (std::size_t Cluster : Result.m_Assignments) {
		for (int Byte = 0; Byte < 8; ++Byte) {
			Hash ^= (static_cast<std::uint64_t>(Cluster) >> (Byte * 8)) & 0xFF;
			Hash *= 0x100000001B3ull;
		}
	}
	return Hash;
}

std::optional<std::size_t> nearest_cluster(std::span<const double> Point, std::span<const std::vector<double>> Centroids) {
	if (Centroids.empty()) return std::nullopt;
	for (const std::vector<double>& Centre : Centroids) {
		if (Centre.size() != Point.size()) return std::nullopt;
	}
	return nearest_centre(Point, Centroids);
}

}
