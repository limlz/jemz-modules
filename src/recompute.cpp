#include "recompute.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <map>

namespace sim {

namespace {

constexpr std::size_t NoLimit = std::numeric_limits<std::size_t>::max();

void add_to_hash(std::uint64_t& Hash, std::uint64_t Value) {
	for (int Byte = 0; Byte < 8; ++Byte) {
		Hash ^= (Value >> (Byte * 8)) & 0xFF;
		Hash *= 0x100000001B3ull;
	}
}

}

TrendingBuilder::TrendingBuilder(std::span<const Interaction> Interactions, const ActionWeights& Weights,
	std::int64_t WindowSeconds)
	: m_Interactions(Interactions), m_Weights(Weights), m_Window(WindowSeconds) {}

std::size_t TrendingBuilder::pass_size() const {
	switch (m_Phase) {
	case Phase::Newest:
	case Phase::Sum: return m_Interactions.size();
	case Phase::Highest:
	case Phase::Scale: return m_Totals.size();
	case Phase::Done: break;
	}
	return 0;
}

void TrendingBuilder::visit(std::size_t Index) {
	switch (m_Phase) {
	case Phase::Newest: {
		const Interaction& Entry = m_Interactions[Index];
		if (Entry.m_Kind != TargetKind::Spot) break;
		m_Newest = m_HasNewest ? std::max(m_Newest, Entry.m_Time) : Entry.m_Time;
		m_HasNewest = true;
		break;
	}
	case Phase::Sum: {
		const Interaction& Entry = m_Interactions[Index];
		if (Entry.m_Kind != TargetKind::Spot) break;
		// Newest - Time in unsigned arithmetic: exact, as Time <= Newest, and it can't overflow.
		const std::uint64_t Age = static_cast<std::uint64_t>(m_Newest) - static_cast<std::uint64_t>(Entry.m_Time);
		if (Age >= static_cast<std::uint64_t>(m_Window)) break;
		const double Weight = action_weight(Entry.m_Action, m_Weights);
		if (Weight <= 0.0) break;
		const auto [Found, Added] = m_IndexOf.try_emplace(Entry.m_Target, m_Totals.size());
		if (Added) m_Totals.emplace_back(Entry.m_Target, 0.0);
		m_Totals[Found->second].second += Weight;
		break;
	}
	case Phase::Highest:
		m_Highest = std::max(m_Highest, m_Totals[Index].second);
		break;
	case Phase::Scale: {
		auto& [Spot, Total] = m_Totals[Index];
		m_Result.emplace(std::move(Spot), std::clamp(Total / m_Highest, 0.0, 1.0));
		break;
	}
	case Phase::Done:
		break;
	}
}

void TrendingBuilder::finish_pass() {
	m_Next = 0;
	switch (m_Phase) {
	case Phase::Newest:
		m_Phase = m_HasNewest && m_Window > 0 ? Phase::Sum : Phase::Done;
		break;
	case Phase::Sum:
		m_IndexOf = {};
		m_Phase = Phase::Highest;
		break;
	case Phase::Highest:
		m_Phase = m_Highest > 0.0 ? Phase::Scale : Phase::Done;
		break;
	case Phase::Scale:
	case Phase::Done:
		m_Totals = {};
		m_Phase = Phase::Done;
		break;
	}
}

std::size_t TrendingBuilder::step(std::size_t Budget) {
	std::size_t Used = 0;
	while (m_Phase != Phase::Done) {
		if (m_Next >= pass_size()) {
			finish_pass();
			continue;
		}
		if (Used == Budget) break;
		++Used;
		visit(m_Next++);
	}
	return Used;
}

TrendingScores recent_trending(std::span<const Interaction> Interactions, const ActionWeights& Weights,
	std::int64_t WindowSeconds) {
	TrendingBuilder Builder(Interactions, Weights, WindowSeconds);
	Builder.step(NoLimit);
	return Builder.take();
}

void shift_times(std::span<Interaction> Records, std::int64_t Newest) {
	if (Records.empty()) return;
	std::int64_t Latest = Records.front().m_Time;
	for (const Interaction& Entry : Records) Latest = std::max(Latest, Entry.m_Time);
	const std::int64_t By = Newest - Latest;
	for (Interaction& Entry : Records) Entry.m_Time += By;
}

const char* recompute_stage_name(RecomputeStage Stage) {
	switch (Stage) {
	case RecomputeStage::Idle: return "idle";
	case RecomputeStage::Preferences: return "preferences";
	case RecomputeStage::Clusters: return "clusters";
	case RecomputeStage::Engagement: return "engagement";
	case RecomputeStage::Trending: return "trending";
	case RecomputeStage::Finished: return "finished";
	}
	return "unknown";
}

void Recompute::start(std::shared_ptr<const RecomputeInputs> Inputs, const RecomputeSettings& Settings) {
	cancel();
	if (!Inputs) return;
	m_Inputs = std::move(Inputs);
	m_Settings = Settings;
	m_Model = std::make_unique<EngagementModel>();
	m_Preferences.emplace(m_Inputs->m_Interactions, m_Inputs->m_Spots, m_Inputs->m_Events, m_Inputs->m_Categories,
		m_Settings.m_Actions);
	m_Stage = RecomputeStage::Preferences;
}

void Recompute::cancel() {
	// Builders first: they hold references into the model and the inputs.
	m_Preferences.reset();
	m_Clusters.reset();
	m_Engagement.reset();
	m_Trending.reset();
	m_Model.reset();
	m_Inputs.reset();
	m_Stage = RecomputeStage::Idle;
	m_UnitsDone = 0;
}

void Recompute::advance() {
	for (;;) {
		switch (m_Stage) {
		case RecomputeStage::Preferences:
			if (!m_Preferences->done()) return;
			m_Model->m_Users = m_Preferences->take();
			m_Preferences.reset();
			// The model keeps the vectors, so k-means gets its own copy (users x categories numbers).
			m_Clusters.emplace(std::span<const std::vector<double>>(m_Model->m_Users.m_Vectors), m_Settings.m_ClusterCount,
				m_Settings.m_Seed, m_Settings.m_MaxIterations);
			m_Stage = RecomputeStage::Clusters;
			break;
		case RecomputeStage::Clusters:
			if (!m_Clusters->done()) return;
			m_Model->m_Clusters = m_Clusters->take();
			m_Clusters.reset();
			m_Engagement.emplace(m_Inputs->m_Interactions, m_Model->m_Users, m_Model->m_Clusters, m_Settings.m_Actions);
			m_Stage = RecomputeStage::Engagement;
			break;
		case RecomputeStage::Engagement:
			if (!m_Engagement->done()) return;
			m_Model->m_Engagement = m_Engagement->take();
			m_Engagement.reset();
			m_Trending.emplace(m_Inputs->m_Interactions, m_Settings.m_Actions, m_Settings.m_TrendingWindowSeconds);
			m_Stage = RecomputeStage::Trending;
			break;
		case RecomputeStage::Trending:
			if (!m_Trending->done()) return;
			m_Model->m_Trending = m_Trending->take();
			m_Trending.reset();
			m_Inputs.reset();   // the model no longer needs them
			m_Stage = RecomputeStage::Finished;
			return;
		case RecomputeStage::Idle:
		case RecomputeStage::Finished:
			return;
		}
	}
}

std::size_t Recompute::step(std::size_t Budget) {
	std::size_t Used = 0;
	for (;;) {
		advance();
		if (!running() || Used == Budget) break;
		const std::size_t Left = Budget - Used;
		switch (m_Stage) {
		case RecomputeStage::Preferences: Used += m_Preferences->step(Left); break;
		case RecomputeStage::Clusters: Used += m_Clusters->step(Left); break;
		case RecomputeStage::Engagement: Used += m_Engagement->step(Left); break;
		case RecomputeStage::Trending: Used += m_Trending->step(Left); break;
		case RecomputeStage::Idle:
		case RecomputeStage::Finished: break;
		}
	}
	m_UnitsDone += Used;
	return Used;
}

EngagementModel Recompute::take() {
	EngagementModel Model = finished() && m_Model ? std::move(*m_Model) : EngagementModel{};
	cancel();
	return Model;
}

std::size_t step_for(Recompute& Job, double SliceMs, std::size_t ChunkUnits, const std::function<double()>& NowMs) {
	if (!Job.running()) return 0;
	const double Start = NowMs();
	std::size_t Done = 0;
	do {
		Done += Job.step(ChunkUnits);
	} while (Job.running() && NowMs() - Start < SliceMs);
	return Done;
}

EngagementModel recompute_now(const RecomputeInputs& Inputs, const RecomputeSettings& Settings) {
	EngagementModel Model;
	Model.m_Users = preference_vectors(Inputs.m_Interactions, Inputs.m_Spots, Inputs.m_Events, Inputs.m_Categories,
		Settings.m_Actions);
	Model.m_Clusters = cluster_kmeans(Model.m_Users.m_Vectors, Settings.m_ClusterCount, Settings.m_Seed,
		Settings.m_MaxIterations);
	Model.m_Engagement = cluster_engagement(Inputs.m_Interactions, Model.m_Users, Model.m_Clusters, Settings.m_Actions);
	Model.m_Trending = recent_trending(Inputs.m_Interactions, Settings.m_Actions, Settings.m_TrendingWindowSeconds);
	return Model;
}

std::size_t apply_model(const EngagementModel& Model, const std::string& User, std::span<RankCandidate> Candidates) {
	const std::size_t Boosted = apply_collaborative(Model.m_Engagement, User, Candidates);
	for (RankCandidate& Candidate : Candidates) {
		const auto Found = Model.m_Trending.find(Candidate.m_Id);
		Candidate.m_RecentTrending = Found != Model.m_Trending.end() ? Found->second : 0.0;
	}
	return Boosted;
}

std::optional<std::size_t> user_cluster(const EngagementModel& Model, const std::string& User) {
	const auto Found = Model.m_Engagement.m_ClusterOf.find(User);
	if (Found == Model.m_Engagement.m_ClusterOf.end()) return std::nullopt;
	return Found->second;
}

std::string cluster_label(const EngagementModel& Model, std::size_t Cluster, std::span<const std::string> Categories) {
	return centroid_label(Model.m_Clusters.m_Centroids, Cluster, Categories);
}

std::string centroid_label(std::span<const std::vector<double>> Centroids, std::size_t Cluster,
	std::span<const std::string> Categories) {
	if (Cluster >= Centroids.size()) return {};
	const AffinityProfile Profile = cluster_profile(Centroids[Cluster], Categories);
	// Categories above 0, strongest first; stable, so ties keep Categories' order.
	std::vector<std::pair<std::string, double>> Ranked;
	for (const std::string& Category : Categories) {
		const auto Found = Profile.find(Category);
		if (Found != Profile.end() && Found->second > 0.0) Ranked.emplace_back(Category, Found->second);
	}
	std::stable_sort(Ranked.begin(), Ranked.end(), [](const auto& A, const auto& B) { return A.second > B.second; });
	std::string Label = "cluster " + std::to_string(Cluster);
	for (std::size_t Index = 0; Index < Ranked.size() && Index < 2; ++Index) Label += (Index == 0 ? ": " : ", ") + Ranked[Index].first;
	return Label;
}

std::vector<std::pair<std::string, double>> top_trending(const EngagementModel& Model, std::size_t Count) {
	return top_scores(Model.m_Trending, Count);
}

std::vector<std::pair<std::string, double>> top_scores(const SpotWeights& Scores, std::size_t Count) {
	std::vector<std::pair<std::string, double>> Top(Scores.begin(), Scores.end());
	const auto Higher = [](const auto& A, const auto& B) { return A.second != B.second ? A.second > B.second : A.first < B.first; };
	const std::size_t Keep = std::min(Count, Top.size());
	std::partial_sort(Top.begin(), Top.begin() + static_cast<std::ptrdiff_t>(Keep), Top.end(), Higher);
	Top.resize(Keep);
	return Top;
}

std::uint64_t model_hash(const EngagementModel& Model) {
	std::uint64_t Hash = 0xCBF29CE484222325ull;
	add_to_hash(Hash, clustering_hash(Model.m_Clusters));
	// In id order, so the hash doesn't depend on the hash table's layout.
	for (const auto& [Spot, Score] : std::map<std::string, double>(Model.m_Trending.begin(), Model.m_Trending.end())) {
		for (unsigned char Char : Spot) add_to_hash(Hash, Char);
		add_to_hash(Hash, std::bit_cast<std::uint64_t>(Score));
	}
	// The engagement behind the collaborative boost (PR #136 review): a tap can change a cluster's
	// totals without moving anyone to another cluster or, with trending_window_days 0, any
	// trending score. Each user's cluster too, as the assignments alone don't name the users.
	const auto add_weights = [&Hash](const SpotWeights& Weights) {
		for (const auto& [Spot, Weight] : std::map<std::string, double>(Weights.begin(), Weights.end())) {
			for (unsigned char Char : Spot) add_to_hash(Hash, Char);
			add_to_hash(Hash, std::bit_cast<std::uint64_t>(Weight));
		}
	};
	for (std::size_t Cluster = 0; Cluster < Model.m_Engagement.m_Totals.size(); ++Cluster) {
		add_to_hash(Hash, Cluster);
		add_weights(Model.m_Engagement.m_Totals[Cluster]);
	}
	for (const auto& [User, Cluster] : std::map<std::string, std::size_t>(Model.m_Engagement.m_ClusterOf.begin(),
			Model.m_Engagement.m_ClusterOf.end())) {
		for (unsigned char Char : User) add_to_hash(Hash, Char);
		add_to_hash(Hash, Cluster);
	}
	return Hash;
}

}
