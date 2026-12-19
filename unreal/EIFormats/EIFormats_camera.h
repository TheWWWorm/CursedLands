#pragma once

#include <vector>
#include "EIFormats.h"
#include "EIFormats_archives.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <map>
#include <string>

// ui/camera_rig.gd's Original style (option camera_style 0: the 2000 game's
// orbit camera) and game/game.gd's view-dependent options. Speeds per second,
// distances in metres, angles in the rig's own radians (yaw grows to the left,
// pitch is negative below the horizon).
namespace ei::camera {

constexpr float Tick = 0.055f;
constexpr float OriginalFov = 39.7175f, ModernFov = 55.0f;
// The original style's distance limits in metres: a soft range the camera springs back into and the hard limits
// it never passes. The original CD 1.06 installer's Camera Settings (CL-257, GitHub #285, owner decision Q-17): the
// field 10 / 50 soft, 3 / 70 hard (CAMERAMIN/MAX(LIMIT)DISTANCETOCARRIER), a village (camera flag 0x200) 6 / 27 and
// 3 / 30 (CAMERABRIEFING...). game.exe's own defaults (FUN_00458870: 4 / 100 / 3 / 80 in both) are the GOG
// release's; with them the soft maximum lay beyond the hard one.
struct DistanceLimits { float min, max, minLimit, maxLimit; };
constexpr DistanceLimits FieldDistance{10.0f, 50.0f, 3.0f, 70.0f}, VillageDistance{6.0f, 27.0f, 3.0f, 30.0f};
inline const DistanceLimits& distanceLimits(bool village) { return village ? VillageDistance : FieldDistance; }
constexpr float MinDistance = FieldDistance.min, MaxDistance = FieldDistance.maxLimit, MinLimit = FieldDistance.minLimit,
	SoftMax = FieldDistance.max;
constexpr float DefaultDistance = 30.0f;
// CameraRig._max_distance: the modern camera's farthest view, by option gfx_far_view.
inline float modernMaxDistance(bool farView) { return farView ? 72.0f : 45.0f; }
// Pitch limits in degrees: the original CD 1.06 installer's Camera Settings (CAMERADEFAULTMINPITCH 30,
// CAMERADEFAULTMAXPITCH 60, CAMERABRIEFINGMINPITCH 40; CL-256, GitHub #285, owner decision Q-17), which the disc
// release ran with. game.exe's own defaults (FUN_00458870: 20 / 80, village 30) apply only where the installer
// wrote nothing (the GOG release). The camera tick (FUN_0040fb30) clamps to them every frame; the village keeps
// the default maximum 60.
constexpr float MinPitch = 30.0f, MaxPitch = 60.0f, VillageMinPitch = 40.0f, VillageMaxPitch = 60.0f;
constexpr float PanRate = 0.1333f, TurnRate = 1.0f / 3.0f;
// The motions' speed factors: the original CD 1.06 installer's Camera Settings (CAMERADEFAULTSCROLLSPEED 1.5,
// ROTATESPEED 0.15, PITCHSPEED 0.0015, ZOOMSPEED 2.0; CL-255, GitHub #285, owner decision Q-17). game.exe
// multiplies each target velocity by its Speed and Power before the ease (key down 0x5eadd0, mouse 0x5eb210) and
// the wheel's 1.05 exponent by the zoom speed (0x5eb540 -> 0x4107a0); the edge scroll takes none. Its own
// defaults (FUN_00458870: all 1.0, the GOG release's) made a tilt jump straight to its limit.
constexpr float ScrollSpeed = 1.5f, RotateSpeed = 0.15f, PitchSpeed = 0.0015f, ZoomSpeed = 2.0f;

// _ease_v: `rate` per 55 ms tick; instant_up starts a motion at once.
inline float easeV(float v, float target, float rate, float ticks, bool instantUp) {
	if (instantUp && std::fabs(target) > std::fabs(v)) return target;
	const float k = rate * ticks;
	if (k >= 1.0f || std::fabs(target - v) < 0.001f) return target;
	return v + (target - v) * k;
}

// Remake (GH-235): the Camera speed row drives the original camera too. Its key and edge pan take
// cam_pan_speed, its key and mouse turns and tilts cam_rotate_speed; the midpoint (50) keeps the
// original's rates, as x0.25 .. x4 (CameraRig.speed_factor).
inline float originalRate(int slider) { return std::pow(2.0f, (float(slider) - 50.0f) / 25.0f); }

// pan_factor: slow close, faster far, over the active soft range (FUN_0040fb30).
inline float panFactor(float distance, const DistanceLimits& L = FieldDistance) {
	return (distance - L.min) / ((L.max - L.min) * 1.125f) + 0.2f;
}

// The camera tick's limiter (FUN_0040fb30), after the zoom step: past a hard limit to it; between a hard limit and
// the soft range pulled back into the soft range, from below and from above alike.
inline float limitDistance(float d, float ticks, const DistanceLimits& L = FieldDistance) {
	if (d < L.minLimit) return L.minLimit;
	if (d < L.min) return std::min(L.min, d + (L.min - d) * ticks * 1.1f / (L.min - L.minLimit));
	if (d > L.maxLimit) return L.maxLimit;
	if (d > L.max) return std::max(L.max, d - (d - L.max) * ticks * 1.1f / (L.maxLimit - L.max));
	return d;
}

// The wheel (FUN_004107a0): distance x 1.05 ^ (-notches x mouse power), within the soft range.
inline float wheelDistance(float distance, float notches, float mousePower, const DistanceLimits& L = FieldDistance) {
	return std::clamp(distance * std::pow(1.05f, -notches * mousePower), L.min, L.max);
}

struct MouseTargets {
	float panX = 0, panY = 0, yaw = 0, pitch = 0;
};
// _original_mouse_targets: integer deltas in the 800 x 600 interface space. A
// horizontal drag starts yaw only; tilt starts when |dy| > |dx| or continues
// while it already runs. Ctrl / Alt pans instead.
inline MouseTargets mouseTargets(float rawX, float rawY, float width, float height, bool modified, float powerX, float powerY, bool reverseX, bool reverseY, bool tilting) {
	const float dx = float(int(float(int(rawX)) * 800.0f / std::max(1.0f, width)));
	const float dy = float(int(float(int(rawY)) * 600.0f / std::max(1.0f, height)));
	MouseTargets out;
	if (modified) {
		out.panX = dx * 0.0025f * powerX / Tick;
		out.panY = dy / 300.0f * powerY / Tick;
		return out;
	}
	const float sx = reverseX ? -1.0f : 1.0f, sy = reverseY ? -1.0f : 1.0f;
	out.yaw = -dx * 0.025f * sx * powerX / Tick;
	if (std::fabs(dy) > std::fabs(dx) || tilting) out.pitch = -dy * (500.0f / 300.0f) * sy * powerY / Tick;
	return out;
}

// Game.selection_glow_enabled: 0 auto, 1 off, 2 on. First person always hides it.
inline bool selectionGlow(int mode, bool directActive, int controlMode) {
	if (directActive) return mode == 2 && controlMode != 3;
	return mode != 1;
}

// CL-543 (the EID3D renderer's hover glow): hover_outline 0 off, 1 the unit under the pointer, 2 that and the
// selected units. The custom-depth stencil a drawn unit is marked with, the same on every seat (a host's unit, a
// guest's replica): 1 under the pointer (over a selection), 2 selected, 0 none; a dead unit has none. The usable
// object under the pointer takes 1 the same way (hovered, never selected). talk_outline (talkMode 1) adds 3 for a
// village character with something to say to this seat's player (its talk light, UEIFigureComponent::LitTalk),
// under the pointer and the selection.
inline int outlineStencil(int mode, bool hovered, bool selected, bool alive, bool talk = false, int talkMode = 0) {
	if (!alive) return 0;
	if (mode > 0 && hovered) return 1;
	if (mode >= 2 && selected) return 2;
	return talkMode > 0 && talk ? 3 : 0;
}

// GitHub #341: the screen areas M_EIOutline rings in, in viewport UV (0..1, y down). Each marked figure's projected
// bounds come in; a figure partly behind the eye covers the whole view. Areas off the view are dropped, the rest are
// clipped to it, and past OutlineBoxes the pair whose union grows least is merged until the rest fit. The shader
// pads them by the ring's width and skips every pixel outside them, so the ring costs its figures' area only.
struct OutlineBox { float x0, y0, x1, y1; };
constexpr int OutlineBoxes = 4;
inline std::vector<OutlineBox> outlineBoxes(const std::vector<OutlineBox>& marked, int most = OutlineBoxes) {
	std::vector<OutlineBox> out;
	for (OutlineBox b : marked) {
		b = {std::max(b.x0, 0.0f), std::max(b.y0, 0.0f), std::min(b.x1, 1.0f), std::min(b.y1, 1.0f)};
		if (b.x0 <= b.x1 && b.y0 <= b.y1) out.push_back(b);
	}
	const auto area = [](const OutlineBox& b) { return (b.x1 - b.x0) * (b.y1 - b.y0); };
	const auto join = [](const OutlineBox& a, const OutlineBox& b) {
		return OutlineBox{std::min(a.x0, b.x0), std::min(a.y0, b.y0), std::max(a.x1, b.x1), std::max(a.y1, b.y1)};
	};
	while (int(out.size()) > std::max(most, 1)) {
		size_t bi = 0, bj = 1;
		float best = 1e30f;
		for (size_t i = 0; i < out.size(); ++i)
			for (size_t j = i + 1; j < out.size(); ++j) {
				const float grow = area(join(out[i], out[j])) - area(out[i]) - area(out[j]);
				if (grow < best) best = grow, bi = i, bj = j;
			}
		out[bi] = join(out[bi], out[bj]);
		out.erase(out.begin() + std::ptrdiff_t(bj));
	}
	return out;
}

// Game.character_light_enabled: 0 auto, 1 off, 2 on.
inline bool characterLight(int mode, bool directActive, bool pathTracing) { return mode == 2 || (mode == 0 && !directActive && !pathTracing); }

// DirectControl.wants: control_mode 0 auto, 1 classic, 2 third, 3 first person.
inline bool wantsDirect(int mode, bool pad) { return mode == 2 || mode == 3 || (mode == 0 && pad); }

// camera_rig.gd _edge_scroll (CL-642): a pointer that left the window (a desktop window without "Keep mouse in
// window") keeps its last position, so only a pointer inside a focused window scrolls at the edges.
inline bool edgeScrollHeard(bool pointerInside, bool windowFocused) { return pointerInside && windowFocused; }

// The port's view number (1 tactical, 2 shoulder, 3 eyes) a control mode asks for.
inline int viewFor(int mode, bool pad) { return !wantsDirect(mode, pad) ? 1 : mode == 3 ? 3 : 2; }

// DirectControl._first_person_view: action animations may keep the eye view.
inline bool eyeViewDuringAction(int view, bool optionKeepsEyes, bool inActionClip) {
	return view == 3 && (optionKeepsEyes || !inActionClip);
}

// camera_track.gd first_pose: a .cam key's EI position and the view's back vector
// (EI space). 36 bytes: time, a word, position, quaternion w x y z.
struct CamPose {
	Vec3 eye, back;
	bool valid = false;
};
inline CamPose firstPose(const unsigned char* bytes, size_t size) {
	CamPose out;
	if (size < 36) return out;
	float v[7];
	std::memcpy(v, bytes + 8, sizeof v);
	for (float f : v)
		if (!std::isfinite(f)) return out;
	Quat q{v[3], v[4], v[5], v[6]};
	const float len2 = q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z;
	if (len2 < 0.000001f) return out;
	const float k = 1.0f / std::sqrt(len2);
	q = {q.w * k, q.x * k, q.y * k, q.z * k};
	out.eye = {v[0], v[1], v[2]};
	// The original's camera looks down its local +z; the back vector is the opposite.
	const Vec3 fwd{2.0f * (q.x * q.z + q.w * q.y), 2.0f * (q.y * q.z - q.w * q.x), 1.0f - 2.0f * (q.x * q.x + q.y * q.y)};
	out.back = {-fwd.x, -fwd.y, -fwd.z};
	out.valid = true;
	return out;
}

// EI-Rebuild's PlayCamera takes the filename, including .cam. Only camera/ entries
// are eligible. Never accept a path or a device name from mission code.
inline bool pathName(const std::string& name) {
	return name.size() > 4 && name.size() <= 240 && name.find('/') == std::string::npos && archives::safePath(name)
		&& lower(name.substr(name.size() - 4)) == ".cam";
}

// WorldClient::PlayCameraPath and Camera::PlaybackStep (EI-Rebuild c3ea939b).
// Key times are game ticks. At exactly the last time the playing bit is still set.
class MissionPath {
	struct Key { float time; Vec3 pos; Quat rot; };
	std::vector<Key> keys;
	size_t current = 0;
	double elapsed = 0;
public:
	static constexpr size_t MaxBytes = 36 * 65536;
	Vec3 pos;
	Quat rot;
	bool playing() const { return !keys.empty(); }
	bool start(const Bytes& data) {
		if (data.empty() || data.size() > MaxBytes || data.size() % 36) return false;
		std::vector<Key> track;
		track.reserve(data.size() / 36);
		for (size_t i = 0; i < data.size(); i += 36) {
			float row[9];
			std::memcpy(row, data.data()+i, 36);
			// Word 1 is reserved. Normalize imported rotations as for the menu camera.
			for (int j = 0; j < 9; ++j)
				if (j != 1 && (!std::isfinite(row[j]) || std::abs(row[j]) > 1e8f)) return false;
			if (!track.empty() && row[0] < track.back().time) return false;
			const float norm = std::sqrt(row[5]*row[5] + row[6]*row[6] + row[7]*row[7] + row[8]*row[8]);
			if (norm < 0.001f) return false;
			track.push_back({row[0], {row[2], row[3], row[4]}, {row[5]/norm, row[6]/norm, row[7]/norm, row[8]/norm}});
		}
		keys.swap(track);
		current = 0;
		elapsed = 0;
		pos = keys.front().pos;
		rot = keys.front().rot;
		return true;
	}
	void advance(double ticks) {
		if (keys.size() < 2 || ticks <= 0) return;  // A single-key view stays fixed.
		elapsed += ticks;
		const double now = keys.front().time + elapsed;
		while (now > keys[current + 1].time) {
			if (++current == keys.size() - 1) {
				pos = keys.back().pos;
				rot = keys.back().rot;
				keys.clear();
				return;
			}
		}
		const auto& a = keys[current];
		const auto& b = keys[current + 1];
		const float u = b.time == a.time ? 0.f : float((now - a.time) / (b.time - a.time));
		pos = {a.pos.x + (b.pos.x-a.pos.x)*u, a.pos.y + (b.pos.y-a.pos.y)*u, a.pos.z + (b.pos.z-a.pos.z)*u};
		rot = anim::slerp(a.rot, b.rot, u);
	}
};

// Mission-local camera files. Bound cumulative work even if a script repeatedly
// reopens the same name. The playback reader copies the keys when playback begins.
class Recordings {
	std::map<std::string, Bytes> files;
	std::string current;
	double time = 0;
	size_t frames = 0, sessions = 0;
public:
	bool recording() const { return !current.empty(); }
	const Bytes* find(const std::string& name) const {
		if (!pathName(name)) return nullptr;
		auto it = files.find(lower(name));
		return it == files.end() ? nullptr : &it->second;
	}
	bool open(const std::string& name) {
		if (!pathName(name) || sessions >= 16 || frames >= MissionPath::MaxBytes / 36) return false;
		// Camera::OpenFile rotates camera.cam before opening any new recording.
		if (auto old = files.extract("camera.cam"); !old.empty()) {
			int next = 1;
			for (const auto& pair : files) {
				const auto& key = pair.first;
				if (key.size() != 14 || key.compare(0, 7, "camera0") != 0) continue;
				const auto digits = key.substr(6, 4);
				if (digits.find_first_not_of("0123456789") == std::string::npos)
					next = std::max(next, (digits[1] - '0') * 100 + (digits[2] - '0') * 10 + (digits[3] - '0') + 1);
			}
			old.key() = "camera" + std::to_string(10000 + next).substr(1) + ".cam";
			files.insert(std::move(old));
		}
		current = lower(name);
		files[current].clear();
		time = 0;
		++sessions;
		return true;
	}
	void append(double ticks, Vec3 pos, Quat rot) {
		if (!recording() || !std::isfinite(ticks) || ticks <= 0 || frames >= MissionPath::MaxBytes / 36) return;
		const float row[] = {float(time), 0, pos.x, pos.y, pos.z, rot.w, rot.x, rot.y, rot.z};
		for (float x : row) if (!std::isfinite(x) || std::abs(x) > 1e8f) return;
		auto& bytes = files.at(current);
		const auto* first = reinterpret_cast<const uint8_t*>(row);
		bytes.insert(bytes.end(), first, first + sizeof(row));
		time += ticks;
		++frames;
	}
	std::string close() {
		std::string name;
		name.swap(current);
		return name;
	}
};

// DirectControl's posture key: a tap crouches or stands, a hold lies down.
constexpr float ProneHold = 0.45f;
// The gait a tap asks for from the current one (0 crawl, 1 sneak, 2 walk, 3 run).
inline int postureTap(int gait) { return gait <= 1 ? 2 : 1; }

// DistantAI.interval: how many decision ticks an idle NPC waits by its distance
// to the nearest party member; 1 near it, or when anything keeps it attentive.
constexpr float DistantNear = 64.0f, DistantFar = 128.0f;
inline int distantInterval(float closestMetres, bool attentive) {
	if (attentive || closestMetres < DistantNear) return 1;
	return closestMetres < DistantFar ? 4 : 8;
}

}  // namespace ei::camera

// EIKeymap's layouts: the classic one's keys are kept apart from the WASD layout's.
namespace ei::keylayout {

inline bool isDirect(const char* action) {
	return action[0] == 'd' && action[1] == 'i' && action[2] == 'r' && action[3] == 'e' && action[4] == 'c' && action[5] == 't' && action[6] == '_';
}

}  // namespace ei::keylayout

namespace ei::viewslots {
// CameraRig.view_slot: each camera style keeps its own shortcuts
// ("modern<n>" the distance and the player's tilt, "orig<n>" the distance and
// the original pitch). An original-style slot never stored recalls the
// settings' CameraShortcut defaults (30 m, the shortcut pitch), as the
// original does; a modern-style slot never stored recalls nothing and the
// view stays (CL-167: the remake's style has no authored shortcut defaults,
// and its 30 m reset read as F9 zooming out).
struct View {
	float distanceCm = 3000.0f;
	float angle = 0.0f;  // modern: tilt offset; original: pitch below the horizon (degrees)
};
inline std::string key(bool modern, int slot) { return (modern ? "modern" : "orig") + std::to_string(slot); }
// The settings' CameraShortcut pitch 45.0 is read as radians (the camera rotates by -(pi/2 + pitch)): 45 rad wraps
// to about 58.31 degrees below the horizon (camera_rig.gd SHORTCUT_PITCH_RAW; AUD-d9e950d: the port used 45).
inline float shortcutPitchDegrees() { return float(std::fmod(45.0, 6.283185307179586) * 57.29577951308232); }
inline View fallback(bool modern) { return {3000.0f, modern ? 0.0f : shortcutPitchDegrees()}; }
// The port's earlier single "view<n>" entries: a pitch of 20 degrees or more
// was stored from the original style, anything less from the modern one.
inline bool legacyFor(bool modern, const View& v) { return modern ? v.angle < 20.0f : v.angle >= 20.0f; }
// False: nothing to recall (a modern slot never stored).
inline bool recall(bool modern, int slot, const std::function<bool(const std::string&, View&)>& stored, View& out) {
	View v;
	if (stored(key(modern, slot), v) || (stored("view" + std::to_string(slot), v) && legacyFor(modern, v))) {
		out = v;
		return true;
	}
	if (modern) return false;
	out = fallback(false);
	return true;
}
}  // namespace ei::viewslots

// camera_rig.gd _needed_terrain_pitch / _eye_line_clear (CL-176): the extra pitch (degrees) that keeps the eye line
// from the look-at point (height lookZ) 1.2 m over the camera ground at 8 points out to the eye. Coarse 3-degree
// steps up to 60, then 5 bisections (~0.1 degree), so turning past a slope lifts the view smoothly instead of in
// jumps. groundAlong(r): the camera ground r metres from the look-at point toward the eye. Metres throughout.
namespace ei::camera {
constexpr float EyeLineClearance = 1.2f;
inline bool eyeLineClear(float pitchDeg, float distance, float lookZ, const std::function<float(float)>& groundAlong) {
	const float p = std::min(pitchDeg, 86.0f) * 0.017453293f;
	for (int i = 1; i <= 8; ++i) {
		const float f = float(i) / 8.0f;
		if (lookZ + distance * f * std::sin(p) < groundAlong(distance * f * std::cos(p)) + EyeLineClearance) return false;
	}
	return true;
}
inline float neededTerrainPitch(float basePitchDeg, float distance, float lookZ, const std::function<float(float)>& groundAlong) {
	float extra = 0.0f;
	while (extra < 60.0f && !eyeLineClear(basePitchDeg + extra, distance, lookZ, groundAlong)) extra += 3.0f;
	if (extra > 0.0f && extra < 60.0f) {
		float lo = extra - 3.0f;
		for (int i = 0; i < 5; ++i) {
			const float mid = (lo + extra) * 0.5f;
			if (eyeLineClear(basePitchDeg + mid, distance, lookZ, groundAlong)) extra = mid; else lo = mid;
		}
	}
	return extra;
}

// PAR-8b51549: the Original style's eye over the ground and the objects near it (game.exe CCamera::ClampAboveObjects
// 0x40e4c0, called by ApplyView 0x40f8b0 every update; ei-rebuild Camera::ClampAboveObjects). An object (extents up
// to 100) counts with its top, fully while the eye is inside its footprint radius and fading out over the next 10;
// the eye sits at least at the highest of these and the terrain's highest point around it (an object lifts it at
// most maxRaise over that terrain, CameraMaxHeight 70), plus the clearance (CameraMinHeight 0, kept at least the
// near plane's reach). Metres; returns the eye's height, never lower than z.
struct EyeObstacle { float x = 0, y = 0, radius = 0, top = 0; };
constexpr float EyeObjectRange = 16.0f, EyeObjectFade = 10.0f, EyeMaxRaise = 70.0f, EyeObjectExtentLimit = 100.0f;
inline float eyeAboveObjects(float x, float y, float z, float terrainMax, const std::vector<EyeObstacle>& objects,
		float clearance, float maxRaise = EyeMaxRaise) {
	float best = 0.0f;
	for (const EyeObstacle& o : objects) {
		const float outside = std::hypot(o.x - x, o.y - y) - o.radius;
		const float factor = outside <= 0.0f ? 1.0f : outside <= EyeObjectFade ? 1.0f - outside * 0.1f : 0.0f;
		best = std::max(best, o.top * factor);
	}
	const float wanted = best > terrainMax ? terrainMax + std::min(best - terrainMax, maxRaise) + clearance
		: std::max(best, terrainMax) + clearance;
	return std::max(z, wanted);
}

// PAR-8b08698: a zone arrival's camera heading. game.exe's Redeploy (0x590700) sends the entrance's #view (degrees in
// map.txt, kept in radians) to the player's camera (0x66ecf0, message 4), which sets it as the heading after
// restoring the view kept when the player last left a zone of the kind (LeaveZone 0x57a780 SaveView 7 battle /
// 6 base; RestoreView 0x4108d0 restores the distance and pitch, not the turn). ApplyView (0x40f8b0) tips the view by
// -(90 deg + pitch) about the heading's right axis, so it looks along (-sin h, cos h) on the map: with the map's Y
// flipped, at Unreal yaw -90 - h. The Original style's yaw is that direction.
inline float arrivalYaw(float headingDegrees) { return -90.0f - headingDegrees; }
// gz20g's arrival keeps no view: a fixed 23 m at 30 degrees (the client's placement handler).
constexpr float FixedArrivalDistance = 23.0f, FixedArrivalPitch = 30.0f;
}  // namespace ei::camera
