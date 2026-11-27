#include "collaborative.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>

namespace sim {

double action_weight(InteractionAction Action, const ActionWeights& Weights) {
	const double Value = Action == InteractionAction::Save ? Weights.m_Save
		: Action == InteractionAction::Going ? Weights.m_Going : Weights.m_Tap;
	return std::isfinite(Value) && Value > 0.0 ? Value : 0.0;
}

double collaborative_boost(double Total, double OwnPart, double Highest) {
	if (!(Highest > 0.0)) return 0.0;
	const double FromOthers = Total - OwnPart;
	return FromOthers > 0.0 ? std::clamp(FromOthers / Highest, 0.0, 1.0) : 0.0;
}

EngagementBuilder::EngagementBuilder(std::span<const Interaction> Interactions, const PreferenceVectors& Users,
	const ClusterResult& Clusters, const ActionWeights& Weights)
	: m_Interactions(Interactions), m_Users(&Users), m_Clusters(&Clusters), m_Weights(Weights),
	  m_MemberCount(std::min(Users.m_Users.size(), Clusters.m_Assignments.size())) {
	const std::size_t ClusterCount = Clusters.m_Centroids.size();
	m_Result.m_Sizes.assign(ClusterCount, 0);
	m_Result.m_Totals.resize(ClusterCount);
	m_Result.m_Highest.assign(ClusterCount, 0.0);
}

std::size_t EngagementBuilder::pass_size() const {
	switch (m_Phase) {
	case Phase::Members: return m_MemberCount;
	case Phase::Own: return m_Interactions.size();
	case Phase::Sum: return m_Sorted.size();
	case Phase::Highest: return m_Result.m_Totals.size();
	case Phase::Done: break;
	}
	return 0;
}

void EngagementBuilder::visit(std::size_t Index) {
	if (m_Phase == Phase::Members) {
		const std::size_t Cluster = m_Clusters->m_Assignments[Index];
		if (Cluster >= m_Result.m_Totals.size()) return;
		if (m_Result.m_ClusterOf.emplace(m_Users->m_Users[Index], Cluster).second) ++m_Result.m_Sizes[Cluster];
		return;
	}
	// Own: each user's strongest action per spot, so a user who tapped a spot twice still counts once.
	const Interaction& Entry = m_Interactions[Index];
	if (Entry.m_Kind != TargetKind::Spot || !m_Result.m_ClusterOf.count(Entry.m_User)) return;
	const double Weight = action_weight(Entry.m_Action, m_Weights);
	if (Weight <= 0.0) return;
	double& Best = m_Result.m_Own[Entry.m_User][Entry.m_Target];
	Best = std::max(Best, Weight);
}

// Sum and Highest walk a map per user or per cluster, one entry per unit, so a big map can't make
// one unit slow.
const SpotWeights& EngagementBuilder::inner_map() const {
	return m_Phase == Phase::Sum ? *m_Sorted[m_Next].second : m_Result.m_Totals[m_Next];
}

void EngagementBuilder::visit_entry() {
	if (m_Phase == Phase::Sum) {
		m_Result.m_Totals[m_Sorted[m_Next].first][m_Entry->first] += m_Entry->second;
	} else {
		m_Result.m_Highest[m_Next] = std::max(m_Result.m_Highest[m_Next], m_Entry->second);
	}
	++m_Entry;
}

void EngagementBuilder::finish_pass() {
	m_Next = 0;
	m_InMap = false;
	switch (m_Phase) {
	case Phase::Members: m_Phase = Phase::Own; break;
	case Phase::Own: {
		// Sum in a fixed order (users sorted by id), so each spot's total adds up the same way on every run.
		std::map<std::string, const SpotWeights*> Sorted;
		for (const auto& [User, Spots] : m_Result.m_Own) Sorted.emplace(User, &Spots);
		m_Sorted.reserve(Sorted.size());
		for (const auto& [User, Spots] : Sorted) m_Sorted.emplace_back(m_Result.m_ClusterOf.at(User), Spots);
		m_Phase = Phase::Sum;
		break;
	}
	case Phase::Sum:
		m_Sorted = {};
		m_Phase = Phase::Highest;
		break;
	case Phase::Highest:
	case Phase::Done:
		m_Phase = Phase::Done;
		break;
	}
}

std::size_t EngagementBuilder::step(std::size_t Budget) {
	std::size_t Used = 0;
	while (m_Phase != Phase::Done) {
		if (m_Next >= pass_size()) {
			finish_pass();
			continue;
		}
		const bool Nested = m_Phase == Phase::Sum || m_Phase == Phase::Highest;
		if (Nested) {
			if (!m_InMap) {
				m_Entry = inner_map().begin();
				m_InMap = true;
			}
			if (m_Entry == inner_map().end()) {
				m_InMap = false;
				++m_Next;
				continue;
			}
		}
		if (Used == Budget) break;
		++Used;
		if (Nested) visit_entry();
		else visit(m_Next++);
	}
	return Used;
}

ClusterEngagement cluster_engagement(std::span<const Interaction> Interactions, const PreferenceVectors& Users,
	const ClusterResult& Clusters, const ActionWeights& Weights) {
	EngagementBuilder Builder(Interactions, Users, Clusters, Weights);
	Builder.step(std::numeric_limits<std::size_t>::max());
	return Builder.take();
}

namespace {

// What one user's boost needs: their cluster's totals and top spot, and their own part.
// m_Totals is null when the user gets no boost at all (not clustered, or alone in the cluster).
struct UserView {
	const SpotWeights* m_Totals = nullptr;
	const SpotWeights* m_Own = nullptr;
	double m_Highest = 0.0;
};

UserView view_of(const ClusterEngagement& Engagement, const std::string& User) {
	UserView View;
	const auto Member = Engagement.m_ClusterOf.find(User);
	if (Member == Engagement.m_ClusterOf.end()) return View;
	const std::size_t Cluster = Member->second;
	if (Engagement.m_Sizes[Cluster] < 2 || !(Engagement.m_Highest[Cluster] > 0.0)) return View;
	View.m_Totals = &Engagement.m_Totals[Cluster];
	View.m_Highest = Engagement.m_Highest[Cluster];
	const auto Mine = Engagement.m_Own.find(User);
	if (Mine != Engagement.m_Own.end()) View.m_Own = &Mine->second;
	return View;
}

// The boost for one spot whose cluster total is Total: the others' part over the top spot's total.
// 0 when only the user engaged with it. The one formula both public functions use.
double boost(const UserView& View, const std::string& Spot, double Total) {
	double OwnPart = 0.0;
	if (View.m_Own) {
		const auto Found = View.m_Own->find(Spot);
		if (Found != View.m_Own->end()) OwnPart = Found->second;
	}
	return collaborative_boost(Total, OwnPart, View.m_Highest);
}

}

SpotWeights collaborative_scores(const ClusterEngagement& Engagement, const std::string& User) {
	SpotWeights Scores;
	const UserView View = view_of(Engagement, User);
	if (!View.m_Totals) return Scores;
	for (const auto& [Spot, Total] : *View.m_Totals) {
		const double Score = boost(View, Spot, Total);
		if (Score > 0.0) Scores.emplace(Spot, Score);
	}
	return Scores;
}

std::size_t apply_collaborative(const ClusterEngagement& Engagement, const std::string& User,
	std::span<RankCandidate> Candidates) {
	const UserView View = view_of(Engagement, User);
	std::size_t Boosted = 0;
	for (RankCandidate& Candidate : Candidates) {
		Candidate.m_Collaborative = 0.0;
		if (!View.m_Totals) continue;
		const auto Found = View.m_Totals->find(Candidate.m_Id);
		if (Found == View.m_Totals->end()) continue;
		Candidate.m_Collaborative = boost(View, Candidate.m_Id, Found->second);
		Boosted += Candidate.m_Collaborative > 0.0 ? 1 : 0;
	}
	return Boosted;
}

}
