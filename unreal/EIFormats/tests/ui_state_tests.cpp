#include "../EIFormats_hud.h"
#include "../EIFormats_camera.h"
#include <limits>
#include "../EIFormats_options.h"
#include "ei_test.h"

#include <cmath>
#include <cstring>
using namespace ei;
using namespace ei::hud;

// Values from game/src/ui/flying_hp.gd readable_layout at 1920 x 1080 (scale 1.8).
EI_TEST_CASE(testFlyingGlyphsLikeRemake, "hit numbers are the numbers picture's glyphs placed as FlyingHP") {
	const auto two = flyingGlyphs(960, 540, 12, 0, 0, 1920, 1080);
	CHECK(two.size() == 2);
	CHECK(near(two[0].rect.x, 945.0f) && near(two[0].rect.y, 529.2f) && near(two[0].rect.w, 14.4f) && near(two[0].rect.h, 21.6f));
	CHECK(near(two[1].rect.x, 959.4f));
	CHECK(near(two[0].source.x, 16.25f) && near(two[0].source.y, 0.25f) && near(two[0].source.w, 16.0f) && near(two[0].source.h, 20.0f));
	CHECK(near(two[1].source.x, 32.25f));
	// Digit 7 is column 3, row 1; a label is the block's 64 x 10 line under the digits.
	const auto crit = flyingGlyphs(960, 540, 7, 2, 0, 1920, 1080);
	CHECK(crit.size() == 2);
	CHECK(near(crit[0].source.x, 48.25f) && near(crit[0].source.y, 20.25f));
	CHECK(near(crit[1].rect.w, 115.2f) && near(crit[1].rect.h, 18.0f));
	CHECK(near(crit[1].source.y, 78.25f) && near(crit[1].source.w, 128.0f) && near(crit[1].source.h, 19.0f));
	// The drift (120 t, -100 t) in layout pixels and the end of its life.
	const auto later = flyingGlyphs(960, 540, 1, 0, 1500, 1920, 1080);
	CHECK(later.size() == 1 && near(later[0].rect.x, (533.0f + 60.0f - 4.0f) * 1.8f));
	CHECK(flyingGlyphs(960, 540, 1, 0, 3100, 1920, 1080).empty());
	CHECK(flyingGlyphs(960, 540, 1, 0, -1, 1920, 1080).empty());
	// Off screen: nothing, as the original's whole-block test.
	CHECK(flyingGlyphs(2, 2, 1, 0, 0, 1920, 1080).empty());
	// At 720p the floor of 1.5 keeps 18 px digits.
	CHECK(near(flyingGlyphs(640, 360, 1, 0, 0, 1280, 720)[0].rect.h, 18.0f));
}

EI_TEST_CASE(testSameTickFlyingGlyphsRemainDistinct, "simultaneous numbers and delayed experience do not overlap") {
	for (const std::array<float, 2> view : {std::array<float, 2>{2560.0f, 1440.0f}, {3840.0f, 2160.0f}}) {
		const int numbers[] = {7, 0, 4, 7, 49, 2147483647};
		const int flags[] = {2, 0, 0, 1, 8, 3};
		std::array<std::vector<FlyingGlyph>, 6> blocks;
		for (size_t i = 0; i < blocks.size(); ++i) {
			blocks[i] = flyingGlyphs(view[0] / 2, view[1] / 2, numbers[i], flags[i],
				flags[i] == 8 ? 200.0f : 700.0f, view[0], view[1], i);
			CHECK(!blocks[i].empty());
			for (size_t j = 0; j < i; ++j) {
				for (const auto& a : blocks[i]) for (const auto& b : blocks[j]) {
					CHECK(a.rect.x + a.rect.w <= b.rect.x || b.rect.x + b.rect.w <= a.rect.x
						|| a.rect.y + a.rect.h <= b.rect.y || b.rect.y + b.rect.h <= a.rect.y);
				}
			}
		}
	}
}

EI_TEST_CASE(testMissionCameraRecording, "Lua camera recording replays bounded keys and rotates the default file") {
	camera::Recordings files;
	CHECK(!files.open("../outside.cam") && !files.open("nul.cam") && !files.open("blank"));
	CHECK(files.open("Camera0007.cam"));
	CHECK(files.open("CAMERA.CAM"));
	files.append(1.5, {10, 2, 3}, {1, 0, 0, 0});
	CHECK(!files.open("z:/bad.cam") && files.recording());
	files.append(0, {}, {});
	files.append(2, {16, 8, 3}, {0, 1, 0, 0});
	CHECK(files.close() == "camera.cam" && files.close().empty());
	files.append(2, {}, {});
	CHECK(files.open("new.cam") && !files.find("camera.cam"));
	const auto* data = files.find("camera0008.CAM");
	CHECK(data && data->size() == 72);
	camera::MissionPath path;
	CHECK(path.start(*data));
	path.advance(0.75);
	CHECK(near(path.pos.x, 13) && near(path.pos.y, 5) && near(path.rot.x, std::sqrt(0.5f)));
	for (int i = 0; i < 13; ++i) CHECK(files.open("new.cam"));
	CHECK(!files.open("overflow.cam"));
	for (int i = 0; i < 66000; ++i) files.append(0.25, {}, {1, 0, 0, 0});
	CHECK(files.find("new.cam")->size() == camera::MissionPath::MaxBytes - 72);
}

EI_TEST_CASE(testMissionCameraPath, "Lua camera path starts at the first key and plays through the final time") {
	const float record[][9] = {{500, 33, 1, 2, 3, 1, 0, 0, 0}, {510, 0, 5, 6, 9, 0, 0, 0, 1}, {515, 0, 7, 8, 10, 0, 0, 0, 1}};
	Bytes bytes(sizeof record);
	std::memcpy(bytes.data(), record, sizeof record);
	camera::MissionPath path;
	CHECK(!path.playing() && path.start(bytes));
	CHECK(path.playing() && near(path.pos.x, 1));
	path.advance(5);
	CHECK(near(path.pos.x, 3) && near(path.pos.y, 4) && near(path.pos.z, 6));
	CHECK(near(path.rot.w, std::sqrt(0.5f)) && near(path.rot.z, std::sqrt(0.5f)));
	CHECK(!path.start(Bytes{0}) && path.playing() && near(path.pos.x, 3));
	path.advance(10);
	CHECK(path.playing() && near(path.pos.x, 7));
	path.advance(0.125f);
	CHECK(!path.playing() && near(path.pos.z, 10));
	bytes.resize(36);
	CHECK(path.start(bytes));
	path.advance(200);
	CHECK(path.playing() && near(path.pos.x, 1));
	const float nan = std::numeric_limits<float>::quiet_NaN();
	std::memcpy(bytes.data()+8, &nan, 4);
	CHECK(!path.start(bytes));
	CHECK(camera::pathName("Camera01.CAM") && !camera::pathName("x") && !camera::pathName("../x.cam"));
	CHECK(!camera::pathName("C:x.cam") && !camera::pathName("a\\x.cam") && !camera::pathName("NUL.cam"));
}

EI_TEST_CASE(testMenuCameraQuaternionIsUnit, "the menu camera pose is normalised as EISpace.quat does: LiA first key is not unit length") {
	// camera/mainmenu.cam in LiA 1.02: [time, u32, pos, w x y z].
	const float record[9] = {0.0f, 0.0f, 77.341f, 14.981f, 14.341f, -0.633f, 0.868f, 0.371f, -0.252f};
	Bytes bytes(36);
	std::memcpy(bytes.data(), record, 36);
	const menu::CamPose pose = menu::camPose(bytes);
	CHECK(pose.valid);
	const float length = std::sqrt(pose.rot.w * pose.rot.w + pose.rot.x * pose.rot.x + pose.rot.y * pose.rot.y + pose.rot.z * pose.rot.z);
	CHECK(std::fabs(length - 1.0f) < 0.0001f);
	CHECK(std::fabs(pose.rot.x / pose.rot.w - 0.868f / -0.633f) < 0.001f);
	// An empty rotation is no rotation.
	const float blank[9] = {};
	std::memcpy(bytes.data(), blank, 36);
	CHECK(menu::camPose(bytes).rot.w == 1.0f);
}

EI_TEST_CASE(testLiaBoardCaptionCleared, "the donor board loses its painted caption to the stone beside it, mirrored") {
	std::vector<uint8_t> rgba(256 * 256 * 4, 0);
	const auto at = [&](int x, int y) {return rgba[size_t(y * 256 + x) * 4];};
	for (int y = 0; y < 256; ++y) for (int x = 0; x < 256; ++x) rgba[size_t(y * 256 + x) * 4] = x >= menu::BoardCaptionX ? 200 : uint8_t(x);
	menu::clearBoardCaption(rgba, 256, 256, 1);
	// The first caption column mirrors the stone's last, the 26th the stone's first.
	CHECK(at(menu::BoardCaptionX, menu::BoardCaptionY) == 164);
	CHECK(at(menu::BoardCaptionX + 25, menu::BoardCaptionY) == 140);
	// Outside the caption nothing changes.
	CHECK(at(menu::BoardCaptionX + menu::BoardCaptionW, menu::BoardCaptionY) == 200);
	CHECK(at(menu::BoardCaptionX, menu::BoardCaptionY - 1) == 200);
}
EI_TEST_CASE(testLiaBoardNeededOnlyWithoutItsArea, "the board is rebuilt when menus.reg leaves the Multiplayer area empty") {
	reg::File withArea, without;
	withArea["MainMenu"]["Multiplayer"].numbers = {354, 265, 495, 308};
	without["MainMenu"]["Multiplayer"].numbers = {0, 0, 0, 0};
	CHECK(!menu::multiplayerBoardNeeded(withArea));
	CHECK(menu::multiplayerBoardNeeded(without));
}

EI_TEST_CASE(testKeyNamesAsTheRemake, "the Options screen names keys as the remake does and lists a double binding in scan order") {
	CHECK(ei::options::keyDisplay("PageUp") == "Page Up");
	CHECK(ei::options::keyDisplay("LeftAlt") == "Alt");
	CHECK(ei::options::keyDisplay("LeftShift") == "Shift");
	CHECK(ei::options::keyDisplay("NumPadSeven") == "Num 7");
	CHECK(ei::options::keyDisplay("F5").empty());
	// Camera forward W | Up: W comes first.
	CHECK(ei::options::keyScan("W") < ei::options::keyScan("Up"));
	CHECK(ei::options::keyScan("Q") < ei::options::keyScan("Delete"));
}
