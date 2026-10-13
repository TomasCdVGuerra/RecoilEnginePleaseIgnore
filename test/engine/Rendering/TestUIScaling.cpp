/* This file is part of the Spring engine (GPL v2 or later), see LICENSE.html */

#include <catch_amalgamated.hpp>

#include <cmath>
#include <algorithm>

#include "Rendering/GlobalRendering.h"
#include "System/Input/MouseInput.h"
#include "RmlUi/Core/Types.h"
#include "RmlUi/Core/Matrix4.h"
#include "RmlUi/Core/Vector4.h"
#include "RmlUi/Core/Rectangle.h"
#include "Game/UI/MouseHandler.h"

// Stubs for engine globals
CMouseHandler* mouse = nullptr;
CGlobalRendering* globalRendering = nullptr;

CGlobalRendering::CGlobalRendering() {}
CGlobalRendering::~CGlobalRendering() {}

void CMouseHandler::MouseMove(int x, int y, int dx, int dy) {}
void CMouseHandler::MousePress(int x, int y, int button) {}
void CMouseHandler::MouseRelease(int x, int y, int button) {}
void CMouseHandler::MouseWheel(float delta) {}
void CMouseHandler::WindowEnter() {}
void CMouseHandler::WindowLeave() {}

namespace {

struct UIScalingFixture {
	CGlobalRendering gr;

	UIScalingFixture()
	{
		globalRendering = &gr;
	}

	~UIScalingFixture()
	{
		globalRendering = nullptr;
	}

	void Setup1xDisplay()
	{
		gr.winSizeX = 1440;
		gr.winSizeY = 900;
		gr.drawableSizeX = 1440;
		gr.drawableSizeY = 900;
		gr.pixelScaleX = 1.0f;
		gr.pixelScaleY = 1.0f;
		gr.viewSizeX = 1440;
		gr.viewSizeY = 900;
		gr.pixelX = 1.0f / 1440.0f;
		gr.pixelY = 1.0f / 900.0f;
	}

	void Setup2xRetinaDisplay()
	{
		gr.winSizeX = 1440;
		gr.winSizeY = 900;
		gr.drawableSizeX = 2880;
		gr.drawableSizeY = 1800;
		gr.pixelScaleX = 2.0f;
		gr.pixelScaleY = 2.0f;
		gr.viewSizeX = 2880;
		gr.viewSizeY = 1800;
		gr.pixelX = 1.0f / 2880.0f;
		gr.pixelY = 1.0f / 1800.0f;
	}

	void SetupFractionalDisplay(float scale)
	{
		gr.winSizeX = 1600;
		gr.winSizeY = 900;
		gr.drawableSizeX = (int)std::round(1600 * scale);
		gr.drawableSizeY = (int)std::round(900 * scale);
		gr.pixelScaleX = scale;
		gr.pixelScaleY = scale;
		gr.viewSizeX = gr.drawableSizeX;
		gr.viewSizeY = gr.drawableSizeY;
		gr.pixelX = 1.0f / float(gr.viewSizeX);
		gr.pixelY = 1.0f / float(gr.viewSizeY);
	}
};

// Transform vector through Rml matrix
Rml::Vector4f MultiplyMatrixVector(const Rml::Matrix4f& mat, const Rml::Vector4f& vec)
{
	Rml::Vector4f result;
	for (int row = 0; row < 4; ++row) {
		result[row] = mat[0][row] * vec[0] +
		              mat[1][row] * vec[1] +
		              mat[2][row] * vec[2] +
		              mat[3][row] * vec[3];
	}
	return result;
}

} // namespace

TEST_CASE_METHOD(UIScalingFixture, "RmlUi Orthographic Projection Matrix Under 1.0x vs 2.0x DPI", "[UIScaling][RmlUi]")
{
	SECTION("1.0x standard display") {
		Setup1xDisplay();

		const int viewport_width = globalRendering->drawableSizeX;
		const int viewport_height = globalRendering->drawableSizeY;

		const float logical_width = (globalRendering->pixelScaleX > 0.0f)
			? ((float) viewport_width / globalRendering->pixelScaleX)
			: (float) viewport_width;
		const float logical_height = (globalRendering->pixelScaleY > 0.0f)
			? ((float) viewport_height / globalRendering->pixelScaleY)
			: (float) viewport_height;

		REQUIRE(logical_width == Catch::Approx(1440.0f));
		REQUIRE(logical_height == Catch::Approx(900.0f));

		const Rml::Matrix4f proj = Rml::Matrix4f::ProjectOrtho(0, logical_width, logical_height, 0, -10000, 10000);

		// Diagonal elements
		REQUIRE(proj[0][0] == Catch::Approx(2.0f / 1440.0f));
		REQUIRE(proj[1][1] == Catch::Approx(-2.0f / 900.0f));
		REQUIRE(proj[3][0] == Catch::Approx(-1.0f));
		REQUIRE(proj[3][1] == Catch::Approx(1.0f));

		// Transform top-left (0, 0) -> NDC (-1, 1)
		const auto tl = MultiplyMatrixVector(proj, {0.0f, 0.0f, 0.0f, 1.0f});
		REQUIRE(tl[0] == Catch::Approx(-1.0f));
		REQUIRE(tl[1] == Catch::Approx(1.0f));

		// Transform bottom-right (1440, 900) -> NDC (1, -1)
		const auto br = MultiplyMatrixVector(proj, {1440.0f, 900.0f, 0.0f, 1.0f});
		REQUIRE(br[0] == Catch::Approx(1.0f));
		REQUIRE(br[1] == Catch::Approx(-1.0f));

		// Transform center (720, 450) -> NDC (0, 0)
		const auto ctr = MultiplyMatrixVector(proj, {720.0f, 450.0f, 0.0f, 1.0f});
		REQUIRE(ctr[0] == Catch::Approx(0.0f).margin(1e-5f));
		REQUIRE(ctr[1] == Catch::Approx(0.0f).margin(1e-5f));
	}

	SECTION("2.0x Retina display") {
		Setup2xRetinaDisplay();

		const int viewport_width = globalRendering->drawableSizeX;   // 2880 physical
		const int viewport_height = globalRendering->drawableSizeY;  // 1800 physical

		const float logical_width = (globalRendering->pixelScaleX > 0.0f)
			? ((float) viewport_width / globalRendering->pixelScaleX)
			: (float) viewport_width;
		const float logical_height = (globalRendering->pixelScaleY > 0.0f)
			? ((float) viewport_height / globalRendering->pixelScaleY)
			: (float) viewport_height;

		// Logical dimensions must equal 1440x900 points
		REQUIRE(logical_width == Catch::Approx(1440.0f));
		REQUIRE(logical_height == Catch::Approx(900.0f));

		const Rml::Matrix4f proj = Rml::Matrix4f::ProjectOrtho(0, logical_width, logical_height, 0, -10000, 10000);

		// The projection matrix elements must be identical to the 1.0x matrix
		REQUIRE(proj[0][0] == Catch::Approx(2.0f / 1440.0f));
		REQUIRE(proj[1][1] == Catch::Approx(-2.0f / 900.0f));
		REQUIRE(proj[3][0] == Catch::Approx(-1.0f));
		REQUIRE(proj[3][1] == Catch::Approx(1.0f));

		// Logical coordinate (1440, 900) reaches right/bottom of physical framebuffer
		const auto br = MultiplyMatrixVector(proj, {1440.0f, 900.0f, 0.0f, 1.0f});
		REQUIRE(br[0] == Catch::Approx(1.0f));
		REQUIRE(br[1] == Catch::Approx(-1.0f));

		// Logical center (720, 450) maps to NDC center (0, 0) which is physical (1440, 900)
		const auto ctr = MultiplyMatrixVector(proj, {720.0f, 450.0f, 0.0f, 1.0f});
		REQUIRE(ctr[0] == Catch::Approx(0.0f).margin(1e-5f));
		REQUIRE(ctr[1] == Catch::Approx(0.0f).margin(1e-5f));
	}

	SECTION("Fractional 1.5x display") {
		SetupFractionalDisplay(1.5f);

		const int viewport_width = globalRendering->drawableSizeX;   // 2400
		const int viewport_height = globalRendering->drawableSizeY;  // 1350

		const float logical_width = (float) viewport_width / globalRendering->pixelScaleX;
		const float logical_height = (float) viewport_height / globalRendering->pixelScaleY;

		REQUIRE(logical_width == Catch::Approx(1600.0f));
		REQUIRE(logical_height == Catch::Approx(900.0f));

		const Rml::Matrix4f proj = Rml::Matrix4f::ProjectOrtho(0, logical_width, logical_height, 0, -10000, 10000);
		const auto br = MultiplyMatrixVector(proj, {1600.0f, 900.0f, 0.0f, 1.0f});
		REQUIRE(br[0] == Catch::Approx(1.0f));
		REQUIRE(br[1] == Catch::Approx(-1.0f));
	}
}

TEST_CASE_METHOD(UIScalingFixture, "Font Rasterization and Physical Sizing Under 1.0x vs 2.0x DPI", "[UIScaling][Font]")
{
	const int baseSize = 23;
	const int baseOutline = 2;

	SECTION("LoadFont raster size calculation") {
		// 1.0x display
		Setup1xDisplay();
		{
			const float scale = globalRendering->pixelScaleY;
			const int rasterSize = std::max(1, (int)std::round(baseSize * scale));
			const int rasterOutline = std::max(1, (int)std::round(baseOutline * scale));
			REQUIRE(rasterSize == 23);
			REQUIRE(rasterOutline == 2);
		}

		// 2.0x Retina
		Setup2xRetinaDisplay();
		{
			const float scale = globalRendering->pixelScaleY;
			const int rasterSize = std::max(1, (int)std::round(baseSize * scale));
			const int rasterOutline = std::max(1, (int)std::round(baseOutline * scale));
			REQUIRE(rasterSize == 46);
			REQUIRE(rasterOutline == 4);
		}

		// 1.5x fractional
		SetupFractionalDisplay(1.5f);
		{
			const float scale = globalRendering->pixelScaleY;
			const int rasterSize = std::max(1, (int)std::round(baseSize * scale));
			const int rasterOutline = std::max(1, (int)std::round(baseOutline * scale));
			REQUIRE(rasterSize == 35);
			REQUIRE(rasterOutline == 3);
		}
	}

	SECTION("glPrint normalized coordinate scaling (FONT_SCALE | FONT_NORM)") {
		// Verify text occupies identical fraction of the screen on 1.0x and 2.0x
		Setup1xDisplay();
		const int fontSize1x = std::max(1, (int)std::round(baseSize * globalRendering->pixelScaleY));
		float s1x = 1.0f;
		s1x *= fontSize1x;
		const float sizeX_1x = s1x * globalRendering->pixelX;
		const float sizeY_1x = s1x * globalRendering->pixelY;

		Setup2xRetinaDisplay();
		const int fontSize2x = std::max(1, (int)std::round(baseSize * globalRendering->pixelScaleY));
		float s2x = 1.0f;
		s2x *= fontSize2x;
		const float sizeX_2x = s2x * globalRendering->pixelX;
		const float sizeY_2x = s2x * globalRendering->pixelY;

		REQUIRE(sizeX_1x == Catch::Approx(23.0f / 1440.0f));
		REQUIRE(sizeY_1x == Catch::Approx(23.0f / 900.0f));
		REQUIRE(sizeX_2x == Catch::Approx(46.0f / 2880.0f));
		REQUIRE(sizeY_2x == Catch::Approx(46.0f / 1800.0f));

		// Must be identical screen coverage
		REQUIRE(sizeX_1x == Catch::Approx(sizeX_2x));
		REQUIRE(sizeY_1x == Catch::Approx(sizeY_2x));
	}

	SECTION("glPrint absolute size scaling (FONT_NORM without FONT_SCALE)") {
		const float absSize = 14.0f;

		Setup1xDisplay();
		float s1x = absSize;
		s1x *= globalRendering->pixelScaleY;
		const float sizeX_1x = s1x * globalRendering->pixelX;

		Setup2xRetinaDisplay();
		float s2x = absSize;
		s2x *= globalRendering->pixelScaleY;
		const float sizeX_2x = s2x * globalRendering->pixelX;

		REQUIRE(sizeX_1x == Catch::Approx(14.0f / 1440.0f));
		REQUIRE(sizeX_2x == Catch::Approx(28.0f / 2880.0f));
		REQUIRE(sizeX_1x == Catch::Approx(sizeX_2x));
	}
}

TEST_CASE_METHOD(UIScalingFixture, "RmlUi Mouse Coordinate Translation to Logical Space", "[UIScaling][RmlUiInput]")
{
	Setup2xRetinaDisplay();

	// MouseHandler passes physical pixels:
	const int physX = 2880;
	const int physY = 1800;

	const int logX = (globalRendering->pixelScaleX > 0.0f) ? (int)std::round(physX / globalRendering->pixelScaleX) : physX;
	const int logY = (globalRendering->pixelScaleY > 0.0f) ? (int)std::round(physY / globalRendering->pixelScaleY) : physY;

	REQUIRE(logX == 1440);
	REQUIRE(logY == 900);

	const int physMidX = 1440;
	const int physMidY = 900;
	const int logMidX = (int)std::round(physMidX / globalRendering->pixelScaleX);
	const int logMidY = (int)std::round(physMidY / globalRendering->pixelScaleY);

	REQUIRE(logMidX == 720);
	REQUIRE(logMidY == 450);
}

TEST_CASE_METHOD(UIScalingFixture, "RmlUi Scissor Region Scaling to Physical Framebuffer Space", "[UIScaling][RmlUiScissor]")
{
	Setup2xRetinaDisplay();

	// Logical scissor region in points
	Rml::Rectanglei region = Rml::Rectanglei::FromPositionSize({100, 50}, {300, 200});
	REQUIRE(region.Left() == 100);
	REQUIRE(region.Top() == 50);
	REQUIRE(region.Right() == 400);
	REQUIRE(region.Bottom() == 250);

	// RenderInterface_GL3_Recoil::SetScissorRegion scales region to physical pixels:
	const float scaleX = globalRendering->pixelScaleX;
	const float scaleY = globalRendering->pixelScaleY;
	region.p0.x = (int)std::round(region.p0.x * scaleX);
	region.p0.y = (int)std::round(region.p0.y * scaleY);
	region.p1.x = (int)std::round(region.p1.x * scaleX);
	region.p1.y = (int)std::round(region.p1.y * scaleY);

	REQUIRE(region.Left() == 200);
	REQUIRE(region.Top() == 100);
	REQUIRE(region.Right() == 800);
	REQUIRE(region.Bottom() == 500);
	REQUIRE(region.Width() == 600);
	REQUIRE(region.Height() == 400);
}

TEST_CASE_METHOD(UIScalingFixture, "Legacy UI (aGui) Mouse Coordinate Translation for Hit-Testing", "[UIScaling][aGui]")
{
	Setup2xRetinaDisplay();

	// Incoming SDL event has logical window coordinates
	const int sdlWinX = 720;
	const int sdlWinY = 450;

	// In Gui::HandleEvent, coordinates are translated using WindowToPixelCoords:
	const int2 p = IMouseInput::WindowToPixelCoords(sdlWinX, sdlWinY);
	const int pixX = p.x;
	const int pixY = p.y;

	REQUIRE(pixX == 1440);
	REQUIRE(pixY == 900);

	// GuiElement::PixelToGlX divides by screensize (drawableSize = 2880):
	const float glX = float(pixX) / float(globalRendering->viewSizeX);
	const float glY = 1.0f - float(pixY) / float(globalRendering->viewSizeY);

	REQUIRE(glX == Catch::Approx(0.5f));
	REQUIRE(glY == Catch::Approx(0.5f));

	// Without WindowToPixelCoords translation, hit-testing would land in the wrong quadrant (0.25, 0.75):
	const float brokenGlX = float(sdlWinX) / float(globalRendering->viewSizeX);
	REQUIRE(brokenGlX == Catch::Approx(0.25f));
}
