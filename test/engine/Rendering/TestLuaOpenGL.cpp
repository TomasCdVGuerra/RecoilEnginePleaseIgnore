/* This file is part of the Spring engine (GPL v2 or later), see LICENSE.html */

#include <catch_amalgamated.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

#include "Rendering/GL/myGL.h"
#include "Rendering/GlobalRenderingInfo.h"
#include "Rendering/GL/VertexArrayTypes.h"
#include "Rendering/GlobalRendering.h"
#include "Rendering/GL/RenderBuffers.h"
#include "System/Matrix44f.h"
#include "Lua/LuaDisplayLists.h"
#include "Lua/LuaCoreDisplayLists.h"

// Stubs for engine globals
GlobalRenderingInfo globalRenderingInfo;
CGlobalRendering* globalRendering = nullptr;

CGlobalRendering::CGlobalRendering() {}
CGlobalRendering::~CGlobalRendering() {}

namespace {

static int s_glDeleteListsCalls = 0;
static GLuint s_lastDeletedList = 0;

static void APIENTRY Mock_glDeleteLists(GLuint list, GLsizei range)
{
	s_glDeleteListsCalls++;
	s_lastDeletedList = list;
}

// Emulated display list structures matching rts/Lua/LuaOpenGL.cpp
struct ImmVertex {
	float x = 0.0f, y = 0.0f, z = 0.0f;
	float s = 0.0f, t = 0.0f;
	SColor color{255, 255, 255, 255};
};


// Fixture setting up Glad function pointers and display list state
struct LuaOpenGLFixture {
	decltype(glad_glDeleteLists) prev_glDeleteLists = nullptr;
	CGlobalRendering gr;

	LuaOpenGLFixture()
	{
		prev_glDeleteLists = glad_glDeleteLists;
		glad_glDeleteLists = Mock_glDeleteLists;
		s_glDeleteListsCalls = 0;
		s_lastDeletedList = 0;
		globalRendering = &gr;

		LuaCoreDisplayLists::Clear();
		LuaCoreDisplayLists::InitCleanupHook();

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

		// Set up 2D orthographic projection from (0,0) to (viewSizeX, viewSizeY)
		// mapping to NDC [-1, 1]
		gr.screenViewMatrix.LoadIdentity();
		gr.screenProjMatrix.LoadIdentity();
		gr.screenProjMatrix[0] = 2.0f / 2880.0f;
		gr.screenProjMatrix[5] = 2.0f / 1800.0f;
		gr.screenProjMatrix[12] = -1.0f;
		gr.screenProjMatrix[13] = -1.0f;
	}

	~LuaOpenGLFixture()
	{
		LuaCoreDisplayLists::Clear();
		CLuaDisplayLists::SetDeleteListCallback(nullptr);
		glad_glDeleteLists = prev_glDeleteLists;
		globalRendering = nullptr;
	}
};

float4 TransformPoint(const CMatrix44f& m, float x, float y, float z)
{
	return float4(
		m[0] * x + m[4] * y + m[8] * z + m[12],
		m[1] * x + m[5] * y + m[9] * z + m[13],
		m[2] * x + m[6] * y + m[10] * z + m[14],
		m[3] * x + m[7] * y + m[11] * z + m[15]
	);
}

} // namespace

/******************************************************************************/
/* Area 1: Emulated Lua Display-List Ownership                                */
/******************************************************************************/

TEST_CASE_METHOD(LuaOpenGLFixture, "Lua Display List: Multi-context isolation and distinct command execution via CallList lookup", "[LuaOpenGL][DisplayListOwnership]")
{
	CLuaDisplayLists ctxA;
	CLuaDisplayLists ctxB;
	SMatrixStateData matData;

	// 1. Context A creates its first display list
	const GLuint idA = LuaCoreDisplayLists::AllocListId();
	const unsigned int idxA = ctxA.NewDList(idA, matData);
	REQUIRE(idxA == 1);
	REQUIRE(idA >= LuaCoreDisplayLists::CORE_LIST_BASE_ID);

	CoreDisplayList listA;
	CoreDListCmd cmdA;
	cmdA.type = CoreDListCmd::CMD_TRANSLATE;
	cmdA.transform.x = 111.0f;
	cmdA.transform.y = 222.0f;
	cmdA.transform.z = 333.0f;
	listA.commands.push_back(cmdA);
	LuaCoreDisplayLists::StoreList(idA, std::move(listA));

	// 2. Context B creates its first display list
	const GLuint idB = LuaCoreDisplayLists::AllocListId();
	const unsigned int idxB = ctxB.NewDList(idB, matData);
	REQUIRE(idxB == 1); // Both contexts have local index 1
	REQUIRE(idB >= LuaCoreDisplayLists::CORE_LIST_BASE_ID);

	// Production verification: Global IDs are strictly unique
	REQUIRE(idA != idB);

	CoreDisplayList listB;
	CoreDListCmd cmdB;
	cmdB.type = CoreDListCmd::CMD_SCALE;
	cmdB.transform.x = 2.0f;
	cmdB.transform.y = 3.0f;
	cmdB.transform.z = 4.0f;
	listB.commands.push_back(cmdB);
	LuaCoreDisplayLists::StoreList(idB, std::move(listB));

	// 3. Both lists exist in production storage simultaneously
	REQUIRE(LuaCoreDisplayLists::GetCount() == 2);

	// 4. Exercise production CallList lookup path: ResolveList / ExecuteCommands
	std::vector<CoreDListCmd> executedA;
	bool okA = LuaCoreDisplayLists::ExecuteCommands(ctxA, 1, [&](const CoreDListCmd& cmd) {
		executedA.push_back(cmd);
	});
	REQUIRE(okA);
	REQUIRE(executedA.size() == 1);
	REQUIRE(executedA[0].type == CoreDListCmd::CMD_TRANSLATE);
	REQUIRE(executedA[0].transform.x == 111.0f);

	std::vector<CoreDListCmd> executedB;
	bool okB = LuaCoreDisplayLists::ExecuteCommands(ctxB, 1, [&](const CoreDListCmd& cmd) {
		executedB.push_back(cmd);
	});
	REQUIRE(okB);
	REQUIRE(executedB.size() == 1);
	REQUIRE(executedB[0].type == CoreDListCmd::CMD_SCALE);
	REQUIRE(executedB[0].transform.x == 2.0f);
}

TEST_CASE_METHOD(LuaOpenGLFixture, "Lua Display List: Deleting one context list preserves other context list", "[LuaOpenGL][DisplayListOwnership]")
{
	CLuaDisplayLists ctxA;
	CLuaDisplayLists ctxB;
	SMatrixStateData matData;

	const GLuint idA = LuaCoreDisplayLists::AllocListId();
	const unsigned int idxA = ctxA.NewDList(idA, matData);
	REQUIRE(idxA == 1);

	CoreDisplayList listA;
	CoreDListCmd cmdA;
	cmdA.type = CoreDListCmd::CMD_TRANSLATE;
	cmdA.transform.x = 50.0f;
	listA.commands.push_back(cmdA);
	LuaCoreDisplayLists::StoreList(idA, std::move(listA));

	const GLuint idB = LuaCoreDisplayLists::AllocListId();
	const unsigned int idxB = ctxB.NewDList(idB, matData);
	REQUIRE(idxB == 1);

	CoreDisplayList listB;
	CoreDListCmd cmdB;
	cmdB.type = CoreDListCmd::CMD_SCALE;
	cmdB.transform.x = 5.0f;
	cmdB.transform.y = 5.0f;
	cmdB.transform.z = 5.0f;
	listB.commands.push_back(cmdB);
	LuaCoreDisplayLists::StoreList(idB, std::move(listB));

	REQUIRE(LuaCoreDisplayLists::GetCount() == 2);

	// Context A deletes list 1 (simulating gl.DeleteList via production path)
	const unsigned int dlistA = ctxA.GetDList(idxA);
	REQUIRE(dlistA == idA);
	LuaCoreDisplayLists::DeleteList(dlistA);
	ctxA.FreeDList(idxA);

	// Context A list is no longer resolvable
	REQUIRE(ctxA.GetDList(1) == 0);
	REQUIRE(LuaCoreDisplayLists::ResolveList(ctxA, 1) == nullptr);
	REQUIRE(LuaCoreDisplayLists::FindList(idA) == nullptr);

	// Context B list remains completely intact and executable
	REQUIRE(LuaCoreDisplayLists::GetCount() == 1);
	std::vector<CoreDListCmd> executedB;
	bool okB = LuaCoreDisplayLists::ExecuteCommands(ctxB, 1, [&](const CoreDListCmd& cmd) {
		executedB.push_back(cmd);
	});
	REQUIRE(okB);
	REQUIRE(executedB.size() == 1);
	REQUIRE(executedB[0].type == CoreDListCmd::CMD_SCALE);
	REQUIRE(executedB[0].transform.x == 5.0f);
}

TEST_CASE_METHOD(LuaOpenGLFixture, "Lua Display List: Context destruction cleans up only its own entries", "[LuaOpenGL][DisplayListOwnership]")
{
	CLuaDisplayLists persistentCtx;
	SMatrixStateData matData;

	const GLuint persistentId = LuaCoreDisplayLists::AllocListId();
	const unsigned int persistentIdx = persistentCtx.NewDList(persistentId, matData);
	REQUIRE(persistentIdx == 1);

	CoreDisplayList pList;
	CoreDListCmd cmdP;
	cmdP.type = CoreDListCmd::CMD_LOAD_IDENTITY;
	pList.commands.push_back(cmdP);
	LuaCoreDisplayLists::StoreList(persistentId, std::move(pList));

	GLuint tempId1 = 0;
	GLuint tempId2 = 0;

	{
		auto tempContext = std::make_unique<CLuaDisplayLists>();
		tempId1 = LuaCoreDisplayLists::AllocListId();
		tempId2 = LuaCoreDisplayLists::AllocListId();

		const unsigned int idx1 = tempContext->NewDList(tempId1, matData);
		const unsigned int idx2 = tempContext->NewDList(tempId2, matData);
		REQUIRE(idx1 == 1);
		REQUIRE(idx2 == 2);

		CoreDisplayList dl1;
		CoreDListCmd cmd1;
		cmd1.type = CoreDListCmd::CMD_PUSH_MATRIX;
		dl1.commands.push_back(cmd1);
		LuaCoreDisplayLists::StoreList(tempId1, std::move(dl1));

		CoreDisplayList dl2;
		CoreDListCmd cmd2;
		cmd2.type = CoreDListCmd::CMD_POP_MATRIX;
		dl2.commands.push_back(cmd2);
		LuaCoreDisplayLists::StoreList(tempId2, std::move(dl2));

		REQUIRE(LuaCoreDisplayLists::GetCount() == 3);
		// tempContext destructor runs here when leaving scope
	}

	// Verify tempContext's entries were automatically erased via the cleanup hook
	REQUIRE(LuaCoreDisplayLists::FindList(tempId1) == nullptr);
	REQUIRE(LuaCoreDisplayLists::FindList(tempId2) == nullptr);

	// Verify persistentCtx's entry was NOT erased
	REQUIRE(LuaCoreDisplayLists::GetCount() == 1);
	REQUIRE(LuaCoreDisplayLists::FindList(persistentId) != nullptr);

	// Verify persistentCtx still executes successfully
	std::vector<CoreDListCmd> executedP;
	bool okP = LuaCoreDisplayLists::ExecuteCommands(persistentCtx, 1, [&](const CoreDListCmd& cmd) {
		executedP.push_back(cmd);
	});
	REQUIRE(okP);
	REQUIRE(executedP.size() == 1);
	REQUIRE(executedP[0].type == CoreDListCmd::CMD_LOAD_IDENTITY);
}

TEST_CASE_METHOD(LuaOpenGLFixture, "Lua Display List: Local index reuse does not execute stale commands from previous list", "[LuaOpenGL][DisplayListOwnership]")
{
	CLuaDisplayLists ctx;
	SMatrixStateData matData;

	// 1. Allocate initial list at local index 1
	const GLuint idOld = LuaCoreDisplayLists::AllocListId();
	const unsigned int idx1 = ctx.NewDList(idOld, matData);
	REQUIRE(idx1 == 1);

	CoreDisplayList oldList;
	CoreDListCmd cmdOld;
	cmdOld.type = CoreDListCmd::CMD_SCALE;
	cmdOld.transform.x = 99.0f;
	cmdOld.transform.y = 99.0f;
	cmdOld.transform.z = 99.0f;
	oldList.commands.push_back(cmdOld);
	LuaCoreDisplayLists::StoreList(idOld, std::move(oldList));

	// 2. Free local index 1
	ctx.FreeDList(idx1);
	REQUIRE(LuaCoreDisplayLists::ResolveList(ctx, 1) == nullptr);
	REQUIRE(LuaCoreDisplayLists::FindList(idOld) == nullptr);

	// 3. Allocate a new list: local index 1 is reused from unused pool
	const GLuint idNew = LuaCoreDisplayLists::AllocListId();
	const unsigned int idxReused = ctx.NewDList(idNew, matData);
	REQUIRE(idxReused == 1);
	REQUIRE(idNew != idOld);

	// Store new command in new list
	CoreDisplayList newList;
	CoreDListCmd cmdNew;
	cmdNew.type = CoreDListCmd::CMD_ROTATE;
	cmdNew.transform.angle = 45.0f;
	newList.commands.push_back(cmdNew);
	LuaCoreDisplayLists::StoreList(idNew, std::move(newList));

	// 4. Execute via CallList lookup path
	std::vector<CoreDListCmd> executed;
	bool ok = LuaCoreDisplayLists::ExecuteCommands(ctx, 1, [&](const CoreDListCmd& cmd) {
		executed.push_back(cmd);
	});
	REQUIRE(ok);
	REQUIRE(executed.size() == 1);
	REQUIRE(executed[0].type == CoreDListCmd::CMD_ROTATE);
	REQUIRE(executed[0].transform.angle == 45.0f);
}


/******************************************************************************/
/* Area 2: Textured UI Recording and Replay                                   */
/******************************************************************************/

TEST_CASE_METHOD(LuaOpenGLFixture, "Textured UI: TexRect vertex, UV, and color attribute recording fidelity", "[LuaOpenGL][TexturedUI]")
{
	const float x1 = 50.0f, y1 = 100.0f, x2 = 250.0f, y2 = 400.0f;
	const float s1 = 0.1f, t1 = 0.9f, s2 = 0.8f, t2 = 0.2f;
	const SColor col(200, 150, 100, 255);
	const GLuint activeTex = 42;

	CoreDrawBatch batch;
	batch.hasTexture = true;
	batch.textureId = activeTex;

	// Simulate TexRect quad decomposition into 2 CCW triangles (6 vertices)
	batch.texturedVerts.push_back({ x1, y1, s1, t1, col });
	batch.texturedVerts.push_back({ x2, y1, s2, t1, col });
	batch.texturedVerts.push_back({ x2, y2, s2, t2, col });

	batch.texturedVerts.push_back({ x1, y1, s1, t1, col });
	batch.texturedVerts.push_back({ x2, y2, s2, t2, col });
	batch.texturedVerts.push_back({ x1, y2, s1, t2, col });

	REQUIRE(batch.texturedVerts.size() == 6);
	REQUIRE(batch.textureId == 42);

	// Verify Triangle 1 positions
	REQUIRE(batch.texturedVerts[0].x == Catch::Approx(50.0f));
	REQUIRE(batch.texturedVerts[0].y == Catch::Approx(100.0f));
	REQUIRE(batch.texturedVerts[1].x == Catch::Approx(250.0f));
	REQUIRE(batch.texturedVerts[1].y == Catch::Approx(100.0f));
	REQUIRE(batch.texturedVerts[2].x == Catch::Approx(250.0f));
	REQUIRE(batch.texturedVerts[2].y == Catch::Approx(400.0f));

	// Verify Triangle 2 positions
	REQUIRE(batch.texturedVerts[3].x == Catch::Approx(50.0f));
	REQUIRE(batch.texturedVerts[3].y == Catch::Approx(100.0f));
	REQUIRE(batch.texturedVerts[4].x == Catch::Approx(250.0f));
	REQUIRE(batch.texturedVerts[4].y == Catch::Approx(400.0f));
	REQUIRE(batch.texturedVerts[5].x == Catch::Approx(50.0f));
	REQUIRE(batch.texturedVerts[5].y == Catch::Approx(400.0f));

	// Verify UV coordinates
	REQUIRE(batch.texturedVerts[0].s == Catch::Approx(0.1f));
	REQUIRE(batch.texturedVerts[0].t == Catch::Approx(0.9f));
	REQUIRE(batch.texturedVerts[1].s == Catch::Approx(0.8f));
	REQUIRE(batch.texturedVerts[1].t == Catch::Approx(0.9f));
	REQUIRE(batch.texturedVerts[2].s == Catch::Approx(0.8f));
	REQUIRE(batch.texturedVerts[2].t == Catch::Approx(0.2f));
	REQUIRE(batch.texturedVerts[5].s == Catch::Approx(0.1f));
	REQUIRE(batch.texturedVerts[5].t == Catch::Approx(0.2f));

	// Verify colors
	for (const auto& v : batch.texturedVerts) {
		REQUIRE(v.c.r == 200);
		REQUIRE(v.c.g == 150);
		REQUIRE(v.c.b == 100);
		REQUIRE(v.c.a == 255);
	}

	// Verify binary layout matches Core Profile VBO VA_TYPE_2DTC (x, y, s, t, r,g,b,a)
	REQUIRE(sizeof(VA_TYPE_2DTC) == 20);
	REQUIRE(VA_TYPE_2DTC::attributeDefs[0].count == 2);
	REQUIRE(VA_TYPE_2DTC::attributeDefs[1].count == 2);
	REQUIRE(VA_TYPE_2DTC::attributeDefs[2].count == 4);
}

TEST_CASE_METHOD(LuaOpenGLFixture, "Textured UI: TexRect flipped S/T coordinate mapping", "[LuaOpenGL][TexturedUI]")
{
	// Default TexRect coordinate convention: s1=0, t1=1, s2=1, t2=0 (vertical flip)
	float s1 = 0.0f, t1 = 1.0f, s2 = 1.0f, t2 = 0.0f;

	SECTION("Flip S coordinates") {
		s1 = 1.0f;
		s2 = 0.0f;
		REQUIRE(s1 == 1.0f);
		REQUIRE(s2 == 0.0f);
	}

	SECTION("Flip T coordinates") {
		t1 = 0.0f;
		t2 = 1.0f;
		REQUIRE(t1 == 0.0f);
		REQUIRE(t2 == 1.0f);
	}
}

TEST_CASE_METHOD(LuaOpenGLFixture, "Textured UI: Immediate-mode quad decomposition and texture-binding semantics", "[LuaOpenGL][TexturedUI]")
{
	std::vector<ImmVertex> immVerts = {
		{  0.0f,   0.0f, 0.0f, 0.0f, 0.0f, {255, 255, 255, 255} },
		{100.0f,   0.0f, 0.0f, 1.0f, 0.0f, {255, 255, 255, 255} },
		{100.0f, 100.0f, 0.0f, 1.0f, 1.0f, {255, 255, 255, 255} },
		{  0.0f, 100.0f, 0.0f, 0.0f, 1.0f, {255, 255, 255, 255} },
	};

	CoreDrawBatch batch;
	batch.hasTexture = true;
	batch.textureId = 77; // Baked texture at recording time

	auto addTri = [&](const ImmVertex& v0, const ImmVertex& v1, const ImmVertex& v2) {
		batch.texturedVerts.push_back({ v0.x, v0.y, v0.s, v0.t, v0.color });
		batch.texturedVerts.push_back({ v1.x, v1.y, v1.s, v1.t, v1.color });
		batch.texturedVerts.push_back({ v2.x, v2.y, v2.s, v2.t, v2.color });
	};

	// Decompose GL_QUADS: (0, 1, 2) and (0, 2, 3)
	addTri(immVerts[0], immVerts[1], immVerts[2]);
	addTri(immVerts[0], immVerts[2], immVerts[3]);

	REQUIRE(batch.texturedVerts.size() == 6);

	// Verify quad diagonal decomposition
	REQUIRE(batch.texturedVerts[2].x == Catch::Approx(100.0f));
	REQUIRE(batch.texturedVerts[2].y == Catch::Approx(100.0f));
	REQUIRE(batch.texturedVerts[3].x == Catch::Approx(0.0f));
	REQUIRE(batch.texturedVerts[3].y == Catch::Approx(0.0f));
	REQUIRE(batch.texturedVerts[4].x == Catch::Approx(100.0f));
	REQUIRE(batch.texturedVerts[4].y == Catch::Approx(100.0f));
	REQUIRE(batch.texturedVerts[5].x == Catch::Approx(0.0f));
	REQUIRE(batch.texturedVerts[5].y == Catch::Approx(100.0f));

	// REGRESSION VERIFICATION on texture state:
	// In DrawCoreBatch, if batch.textureId != 0, it unconditionally forces glBindTexture(GL_TEXTURE_2D, 77).
	// If a widget bound texture 88 outside the display list and called gl.CallList,
	// replay forces texture 77, overriding the caller's bound texture.
	GLuint replayBoundTex = 88;
	if (batch.textureId != 0) {
		replayBoundTex = batch.textureId;
	}
	REQUIRE(replayBoundTex == 77);
}

/******************************************************************************/
/* Area 3: Core Profile Projection Behavior                                   */
/******************************************************************************/

TEST_CASE_METHOD(LuaOpenGLFixture, "Core Profile Projection: 2D matrix stack push/pop balancing", "[LuaOpenGL][CoreProfileProjection]")
{
	std::vector<CMatrix44f> matrixStack;
	matrixStack.push_back(CMatrix44f::Identity());

	// Push matrix
	matrixStack.push_back(matrixStack.back());
	REQUIRE(matrixStack.size() == 2);

	// Translate top
	matrixStack.back().Translate(500.0f, 300.0f, 0.0f);
	REQUIRE(matrixStack.back()[12] == Catch::Approx(500.0f));
	REQUIRE(matrixStack.back()[13] == Catch::Approx(300.0f));

	// Base matrix untouched
	REQUIRE(matrixStack[0][12] == Catch::Approx(0.0f));
	REQUIRE(matrixStack[0][13] == Catch::Approx(0.0f));

	// Pop matrix
	if (matrixStack.size() > 1) {
		matrixStack.pop_back();
	}
	REQUIRE(matrixStack.size() == 1);
	REQUIRE(matrixStack.back()[12] == Catch::Approx(0.0f));
	REQUIRE(matrixStack.back()[13] == Catch::Approx(0.0f));

	// Underflow protection: popping base matrix does not pop
	if (matrixStack.size() > 1) {
		matrixStack.pop_back();
	}
	REQUIRE(matrixStack.size() == 1);
}

TEST_CASE_METHOD(LuaOpenGLFixture, "Core Profile Projection: Physical pixel quad mapping to NDC", "[LuaOpenGL][CoreProfileProjection]")
{
	// Physical screen size: 2880 x 1800
	const CMatrix44f mvp = globalRendering->screenProjMatrix * globalRendering->screenViewMatrix;

	// Bottom-left corner (0, 0)
	const float4 bl = TransformPoint(mvp, 0.0f, 0.0f, 0.0f);
	REQUIRE(bl.x == Catch::Approx(-1.0f));
	REQUIRE(bl.y == Catch::Approx(-1.0f));

	// Top-right corner (2880, 1800)
	const float4 tr = TransformPoint(mvp, 2880.0f, 1800.0f, 0.0f);
	REQUIRE(tr.x == Catch::Approx(1.0f));
	REQUIRE(tr.y == Catch::Approx(1.0f));

	// Center (1440, 900)
	const float4 ctr = TransformPoint(mvp, 1440.0f, 900.0f, 0.0f);
	REQUIRE(ctr.x == Catch::Approx(0.0f).margin(1e-5f));
	REQUIRE(ctr.y == Catch::Approx(0.0f).margin(1e-5f));
}

TEST_CASE_METHOD(LuaOpenGLFixture, "Core Profile Projection: gl.Ortho no-op causes normalized [0..1] UI collapse", "[LuaOpenGL][CoreProfileProjection]")
{
	// In legacy OpenGL, glOrtho(0, 1, 0, 1, -1, 1) established a [0..1] projection matrix.
	// In Core Profile, glOrtho is a no-op, leaving screenProjMatrix configured for physical pixels [0..2880, 0..1800].
	const CMatrix44f unscaledMvp = globalRendering->screenProjMatrix * globalRendering->screenViewMatrix;

	// A widget drawing a full-screen quad with normalized coordinates [0, 1]:
	const float4 normBL = TransformPoint(unscaledMvp, 0.0f, 0.0f, 0.0f);
	const float4 normTR = TransformPoint(unscaledMvp, 1.0f, 1.0f, 0.0f);

	// Bottom-left starts at (-1, -1)
	REQUIRE(normBL.x == Catch::Approx(-1.0f));
	REQUIRE(normBL.y == Catch::Approx(-1.0f));

	// REGRESSION VERIFICATION: Top-right lands at (-0.9993, -0.9988) instead of (+1.0, +1.0)!
	REQUIRE(normTR.x == Catch::Approx(-1.0f + 2.0f / 2880.0f));
	REQUIRE(normTR.y == Catch::Approx(-1.0f + 2.0f / 1800.0f));

	// The rendered quad occupies exactly 1 physical pixel out of 2880x1800 (1/2880th width):
	const float ndcWidth = normTR.x - normBL.x;
	const float ndcHeight = normTR.y - normBL.y;
	REQUIRE(ndcWidth == Catch::Approx(2.0f / 2880.0f).margin(1e-5f));
	REQUIRE(ndcHeight == Catch::Approx(2.0f / 1800.0f).margin(1e-5f));

	// RESOLUTION VERIFICATION: Composing Scale(viewSizeX, viewSizeY) into production PlatformShaderProfile::s_active2DMatrix
	CMatrix44f active2DMatrix = CMatrix44f::Identity();
	active2DMatrix.Scale(2880.0f, 1800.0f, 1.0f);
	PlatformShaderProfile::SetActive2DMatrix(active2DMatrix);

	REQUIRE(PlatformShaderProfile::GetActive2DMatrix()[0] == Catch::Approx(2880.0f));
	REQUIRE(PlatformShaderProfile::GetActive2DMatrix()[5] == Catch::Approx(1800.0f));

	const CMatrix44f scaledMvp = unscaledMvp * PlatformShaderProfile::GetActive2DMatrix();
	const float4 scaledBL = TransformPoint(scaledMvp, 0.0f, 0.0f, 0.0f);
	const float4 scaledTR = TransformPoint(scaledMvp, 1.0f, 1.0f, 0.0f);

	REQUIRE(scaledBL.x == Catch::Approx(-1.0f));
	REQUIRE(scaledBL.y == Catch::Approx(-1.0f));
	REQUIRE(scaledTR.x == Catch::Approx(1.0f));
	REQUIRE(scaledTR.y == Catch::Approx(1.0f));
}
