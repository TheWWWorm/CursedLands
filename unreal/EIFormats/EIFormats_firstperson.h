#pragma once

#include "EIFormats.h"

#include <cmath>
#include <map>
#include <set>
#include <tuple>
#include <vector>

// FirstPersonBody (ei/first_person_body.gd): the local view's torso. The neck is
// lowered into its collar and each complete open rim capped, so looking down
// shows a closed chest rather than the inside of the figure. The rest of the
// torso, its UVs and the original mesh stay as they were. EI space: z is up, the
// remake's z is -y here (ei_space.gd vec).
namespace ei::firstperson {

struct Neck {
	Vec3 center;          // the head bone in the torso's space
	float collar = 0;     // the collar height: 42 % of the way from the shoulders to the head
	float radius = 0;     // 35 % of the shoulders' width
	bool valid = false;
};

// EIUnitModel's _view_neck from the head and hand-root bones.
inline Neck neckFrom(const Vec3& head, const Vec3& left, const Vec3& right) {
	Neck n;
	const float shoulder = std::max(left.z, right.z);
	if (head.z <= shoulder + 0.02f) return n;
	n.center = head;
	n.collar = shoulder + (head.z - shoulder) * 0.42f;
	n.radius = std::fabs(left.x - right.x) * 0.35f;
	n.valid = true;
	return n;
}

// _close_neck over the whole mesh. Returns the vertices that moved (the rim the
// camera must clear), in the mesh's space.
inline std::vector<Vec3> closeNeck(FigMesh& m, const Neck& neck) {
	using Key = std::tuple<long, long, long>;
	const auto keyOf = [](const Vec3& v) {
		return Key(std::lround(v.x / 0.00001f), std::lround(v.y / 0.00001f), std::lround(v.z / 0.00001f));
	};
	std::vector<bool> lowered(m.positions.size(), false);
	std::vector<Key> keys(m.positions.size());
	for (size_t i = 0; i < m.positions.size(); ++i) {
		const Vec3& v = m.positions[i];
		// Work inside the neck column only; raised armour shoulders stay intact.
		const float dx = v.x - neck.center.x, dy = v.y - neck.center.y;
		lowered[i] = v.z > neck.collar && std::sqrt(dx * dx + dy * dy) < neck.radius;
		keys[i] = keyOf(v);
	}
	// Position keys weld UV / normal seams for topology only.
	std::map<std::pair<Key, Key>, std::pair<uint32_t, uint32_t>> edges;
	for (size_t t = 0; t + 2 < m.indices.size(); t += 3) {
		for (int j = 0; j < 3; ++j) {
			const uint32_t a = m.indices[t + j], b = m.indices[t + (j + 1) % 3];
			const auto reverse = edges.find({keys[b], keys[a]});
			if (reverse != edges.end()) edges.erase(reverse);
			else edges[{keys[a], keys[b]}] = {a, b};
		}
	}
	// Cap each complete neck rim separately, without bridging it to unrelated
	// clothing edges.
	std::vector<std::pair<uint32_t, uint32_t>> pending;
	for (const auto& e : edges) pending.push_back(e.second);
	std::vector<std::vector<std::pair<uint32_t, uint32_t>>> rims;
	while (!pending.empty()) {
		std::vector<std::pair<uint32_t, uint32_t>> rim{pending.back()};
		pending.pop_back();
		std::set<Key> connected{keys[rim[0].first], keys[rim[0].second]};
		bool growing = true;
		while (growing) {
			growing = false;
			for (int i = int(pending.size()) - 1; i >= 0; --i) {
				const auto edge = pending[size_t(i)];
				if (connected.count(keys[edge.first]) || connected.count(keys[edge.second])) {
					connected.insert(keys[edge.first]);
					connected.insert(keys[edge.second]);
					rim.push_back(edge);
					pending.erase(pending.begin() + i);
					growing = true;
				}
			}
		}
		bool complete = rim.size() >= 3;
		for (const auto& edge : rim) complete = complete && lowered[edge.first] && lowered[edge.second];
		if (complete) rims.push_back(std::move(rim));
	}
	std::vector<Vec3> moved;
	for (size_t i = 0; i < lowered.size(); ++i) {
		if (!lowered[i]) continue;
		m.positions[i].z = neck.collar;
		m.normals[i] = {0, 0, 1};
		moved.push_back(m.positions[i]);
	}
	for (const auto& rim : rims) {
		std::map<Key, uint32_t> rimVertices;
		for (const auto& edge : rim) {
			rimVertices[keys[edge.first]] = edge.first;
			rimVertices[keys[edge.second]] = edge.second;
		}
		Vec3 at{0, 0, 0};
		uint32_t front = rimVertices.begin()->second;
		for (const auto& [key, i] : rimVertices) {
			at = {at.x + m.positions[i].x, at.y + m.positions[i].y, at.z + m.positions[i].z};
			// The remake's largest z is the smallest EI y.
			if (m.positions[i].y < m.positions[front].y) front = i;
		}
		const float n = float(rimVertices.size());
		at = {at.x / n, at.y / n, at.z / n};
		// The front and back neck UVs are separate atlas islands: fill the
		// closed collar with the opaque front-neck texel instead.
		const Vec2 tex = m.uv[front];
		for (size_t i = 0; i < lowered.size(); ++i)
			if (lowered[i]) m.uv[i] = tex;
		// Reverse each boundary edge so the cap shares it with the neck band.
		for (const auto& edge : rim) {
			const uint32_t start = uint32_t(m.positions.size());
			const Vec3 corners[3] = {m.positions[edge.second], m.positions[edge.first], at};
			for (const Vec3& c : corners) {
				m.positions.push_back(c);
				m.normals.push_back({0, 0, 1});
				m.uv.push_back(tex);
			}
			m.indices.insert(m.indices.end(), {start, start + 1, start + 2});
		}
	}
	return moved;
}

}  // namespace ei::firstperson
