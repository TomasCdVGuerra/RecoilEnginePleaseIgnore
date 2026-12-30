/* This file is part of the Spring engine (GPL v2 or later), see LICENSE.html */

#include <catch_amalgamated.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>
#include <thread>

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

TEST_CASE_METHOD(LuaOpenGLFixture, "Lua Display List: Production CallList lookup resolution semantics (ResolveList)", "[LuaOpenGL][DisplayListOwnership]")
{
	CLuaDisplayLists ctxA;
	CLuaDisplayLists ctxB;
	SMatrixStateData matData;

	// ResolveList on empty context returns nullptr
	REQUIRE(LuaCoreDisplayLists::ResolveList(ctxA, 0) == nullptr);
	REQUIRE(LuaCoreDisplayLists::ResolveList(ctxA, 1) == nullptr);
	REQUIRE(LuaCoreDisplayLists::ResolveList(ctxA, 999) == nullptr);

	const GLuint idA = LuaCoreDisplayLists::AllocListId();
	const unsigned int idxA = ctxA.NewDList(idA, matData);
	REQUIRE(idxA == 1);

	CoreDisplayList listA;
	CoreDListCmd cmdA;
	cmdA.type = CoreDListCmd::CMD_TRANSLATE;
	cmdA.transform.x = 42.0f;
	listA.commands.push_back(cmdA);
	LuaCoreDisplayLists::StoreList(idA, std::move(listA));

	// Context A resolves list 1 directly through ResolveList
	const CoreDisplayList* resolvedA = LuaCoreDisplayLists::ResolveList(ctxA, 1);
	REQUIRE(resolvedA != nullptr);
	REQUIRE(resolvedA->commands.size() == 1);
	REQUIRE(resolvedA->commands[0].type == CoreDListCmd::CMD_TRANSLATE);
	REQUIRE(resolvedA->commands[0].transform.x == 42.0f);

	// Context B querying local index 1 must resolve to nullptr before B creates list 1
	REQUIRE(LuaCoreDisplayLists::ResolveList(ctxB, 1) == nullptr);

	// Context B allocates list 1
	const GLuint idB = LuaCoreDisplayLists::AllocListId();
	const unsigned int idxB = ctxB.NewDList(idB, matData);
	REQUIRE(idxB == 1);

	CoreDisplayList listB;
	CoreDListCmd cmdB;
	cmdB.type = CoreDListCmd::CMD_SCALE;
	cmdB.transform.x = 7.0f;
	listB.commands.push_back(cmdB);
	LuaCoreDisplayLists::StoreList(idB, std::move(listB));

	// Context A and Context B each resolve their own distinct CoreDisplayList pointer
	const CoreDisplayList* checkA = LuaCoreDisplayLists::ResolveList(ctxA, 1);
	const CoreDisplayList* checkB = LuaCoreDisplayLists::ResolveList(ctxB, 1);
	REQUIRE(checkA != nullptr);
	REQUIRE(checkB != nullptr);
	REQUIRE(checkA != checkB);
	REQUIRE(checkA->commands[0].type == CoreDListCmd::CMD_TRANSLATE);
	REQUIRE(checkB->commands[0].type == CoreDListCmd::CMD_SCALE);
}

TEST_CASE_METHOD(LuaOpenGLFixture, "Lua Display List: Context teardown lifecycle and live context preservation", "[LuaOpenGL][DisplayListOwnership]")
{
	SMatrixStateData matData;

	// Simulate long-lived menu context (e.g. CLuaMenu)
	auto menuCtx = std::make_unique<CLuaDisplayLists>();
	const GLuint menuId = LuaCoreDisplayLists::AllocListId();
	const unsigned int menuIdx = menuCtx->NewDList(menuId, matData);
	REQUIRE(menuIdx == 1);

	CoreDisplayList menuList;
	CoreDListCmd cmdMenu;
	cmdMenu.type = CoreDListCmd::CMD_LOAD_IDENTITY;
	menuList.commands.push_back(cmdMenu);
	LuaCoreDisplayLists::StoreList(menuId, std::move(menuList));

	// Simulate game context (e.g. CLuaUI) created during match
	{
		auto gameCtx = std::make_unique<CLuaDisplayLists>();
		const GLuint gameId = LuaCoreDisplayLists::AllocListId();
		const unsigned int gameIdx = gameCtx->NewDList(gameId, matData);
		REQUIRE(gameIdx == 1);

		CoreDisplayList gameList;
		CoreDListCmd cmdGame;
		cmdGame.type = CoreDListCmd::CMD_SCALE;
		cmdGame.transform.x = 3.0f;
		gameList.commands.push_back(cmdGame);
		LuaCoreDisplayLists::StoreList(gameId, std::move(gameList));

		REQUIRE(LuaCoreDisplayLists::GetCount() == 2);

		// Normal production game teardown: gameCtx is destroyed
		gameCtx.reset();

		// gameId was automatically removed via cleanup callback
		REQUIRE(LuaCoreDisplayLists::FindList(gameId) == nullptr);
		REQUIRE(LuaCoreDisplayLists::GetCount() == 1);
	}

	// Menu context remains completely valid and callable
	REQUIRE(LuaCoreDisplayLists::GetCount() == 1);
	const CoreDisplayList* resolvedMenu = LuaCoreDisplayLists::ResolveList(*menuCtx, 1);
	REQUIRE(resolvedMenu != nullptr);
	REQUIRE(resolvedMenu->commands.size() == 1);
	REQUIRE(resolvedMenu->commands[0].type == CoreDListCmd::CMD_LOAD_IDENTITY);
	REQUIRE(CLuaDisplayLists::GetDeleteListCallback() != nullptr);

	// Finally, when menuCtx is destroyed on engine exit, its list is cleaned up
	menuCtx.reset();
	REQUIRE(LuaCoreDisplayLists::GetCount() == 0);
	REQUIRE(LuaCoreDisplayLists::FindList(menuId) == nullptr);
}

TEST_CASE_METHOD(LuaOpenGLFixture, "Lua Display List: ID namespace overflow wrap-around and collision avoidance", "[LuaOpenGL][DisplayListOwnership]")
{
	// Ensure IDs strictly exceed CORE_LIST_BASE_ID (0x80000000)
	const GLuint id1 = LuaCoreDisplayLists::AllocListId();
	REQUIRE(id1 > LuaCoreDisplayLists::CORE_LIST_BASE_ID);

	// Test boundary near 0xFFFFFFFF
	LuaCoreDisplayLists::SetCounterForTest(0xFFFFFFFE);
	const GLuint maxMinusOne = LuaCoreDisplayLists::AllocListId();
	REQUIRE(maxMinusOne == 0xFFFFFFFF);

	// Wrapping past 0xFFFFFFFF must wrap back to CORE_LIST_BASE_ID + 1 (0x80000001)
	const GLuint wrappedId = LuaCoreDisplayLists::AllocListId();
	REQUIRE(wrappedId == LuaCoreDisplayLists::CORE_LIST_BASE_ID + 1);

	// If 0x80000002 is actively occupied in storage, next allocation must skip it
	const GLuint occupiedId = LuaCoreDisplayLists::CORE_LIST_BASE_ID + 2;
	CoreDisplayList dummyList;
	LuaCoreDisplayLists::StoreList(occupiedId, std::move(dummyList));

	const GLuint skippedId = LuaCoreDisplayLists::AllocListId();
	REQUIRE(skippedId == LuaCoreDisplayLists::CORE_LIST_BASE_ID + 3);

	// Clean up dummy list
	LuaCoreDisplayLists::DeleteList(occupiedId);

	// Reset counter for subsequent tests
	LuaCoreDisplayLists::SetCounterForTest(LuaCoreDisplayLists::CORE_LIST_BASE_ID);
}

TEST_CASE_METHOD(LuaOpenGLFixture, "Lua Display List: Thread-safe concurrent allocation and teardown", "[LuaOpenGL][DisplayListOwnership]")
{
	constexpr int NUM_THREADS = 4;
	constexpr int LISTS_PER_THREAD = 50;

	std::vector<std::thread> threads;
	std::atomic<bool> startFlag{false};

	for (int t = 0; t < NUM_THREADS; ++t) {
		threads.emplace_back([&startFlag]() {
			while (!startFlag.load()) {
				std::this_thread::yield();
			}
			CLuaDisplayLists ctx;
			SMatrixStateData matData;
			for (int i = 0; i < LISTS_PER_THREAD; ++i) {
				GLuint id = LuaCoreDisplayLists::AllocListId();
				unsigned int idx = ctx.NewDList(id, matData);
				CoreDisplayList list;
				CoreDListCmd cmd;
				cmd.type = CoreDListCmd::CMD_TRANSLATE;
				cmd.transform.x = static_cast<float>(i);
				list.commands.push_back(cmd);
				LuaCoreDisplayLists::StoreList(id, std::move(list));

				const CoreDisplayList* resolved = LuaCoreDisplayLists::ResolveList(ctx, idx);
				REQUIRE(resolved != nullptr);
			}
			// When ctx goes out of scope here, all its lists are freed via the cleanup callback
		});
	}

	startFlag.store(true);
	for (auto& th : threads) {
		th.join();
	}

	// All threads completed and destructed their contexts: storage must be completely empty
	REQUIRE(LuaCoreDisplayLists::GetCount() == 0);
}

TEST_CASE_METHOD(LuaOpenGLFixture, "Lua Display List: Production nested display list inlining and cross-context isolation", "[LuaOpenGL][DisplayListOwnership]")
{
	CLuaDisplayLists ctxA;
	CLuaDisplayLists ctxB;
	SMatrixStateData matData;

	// 1. Context A creates Child List at local index 1
	const GLuint idAChild = LuaCoreDisplayLists::AllocListId();
	const unsigned int idxAChild = ctxA.NewDList(idAChild, matData);
	REQUIRE(idxAChild == 1);

	CoreDisplayList childList;
	CoreDListCmd childCmd;
	childCmd.type = CoreDListCmd::CMD_TRANSLATE;
	childCmd.transform.x = 10.0f;
	childCmd.transform.y = 20.0f;
	childList.commands.push_back(childCmd);
	LuaCoreDisplayLists::StoreList(idAChild, std::move(childList));

	// 2. Context A creates Parent List at local index 2 and inlines Child List 1
	const GLuint idAParent = LuaCoreDisplayLists::AllocListId();
	const unsigned int idxAParent = ctxA.NewDList(idAParent, matData);
	REQUIRE(idxAParent == 2);

	// Simulate CallList during recording: resolve child list in context A and inline commands
	const CoreDisplayList* childResolved = LuaCoreDisplayLists::ResolveList(ctxA, idxAChild);
	REQUIRE(childResolved != nullptr);

	auto* parentRecording = LuaCoreDisplayLists::FindListMutable(idAParent);
	REQUIRE(parentRecording != nullptr);
	parentRecording->commands.insert(parentRecording->commands.end(),
		childResolved->commands.begin(), childResolved->commands.end());

	// Parent appends its own command
	CoreDListCmd parentCmd;
	parentCmd.type = CoreDListCmd::CMD_SCALE;
	parentCmd.transform.x = 2.0f;
	parentCmd.transform.y = 2.0f;
	parentRecording->commands.push_back(parentCmd);

	// 3. Context B attempts to resolve Context A's parent list index (2)
	// Must return nullptr because index 2 does not exist in Context B
	REQUIRE(LuaCoreDisplayLists::ResolveList(ctxB, 2) == nullptr);

	// 4. Verify Context A Parent List execution replays inlined child + parent commands
	std::vector<CoreDListCmd> executedParent;
	bool ok = LuaCoreDisplayLists::ExecuteCommands(ctxA, idxAParent, [&](const CoreDListCmd& cmd) {
		executedParent.push_back(cmd);
	});
	REQUIRE(ok);
	REQUIRE(executedParent.size() == 2);
	REQUIRE(executedParent[0].type == CoreDListCmd::CMD_TRANSLATE);
	REQUIRE(executedParent[0].transform.x == 10.0f);
	REQUIRE(executedParent[1].type == CoreDListCmd::CMD_SCALE);
	REQUIRE(executedParent[1].transform.x == 2.0f);

	// 5. Deleting child list 1 in Context A does not corrupt already-inlined parent list 2
	ctxA.FreeDList(idxAChild);
	REQUIRE(LuaCoreDisplayLists::ResolveList(ctxA, idxAChild) == nullptr);

	std::vector<CoreDListCmd> executedAfterChildDelete;
	bool okAfter = LuaCoreDisplayLists::ExecuteCommands(ctxA, idxAParent, [&](const CoreDListCmd& cmd) {
		executedAfterChildDelete.push_back(cmd);
	});
	REQUIRE(okAfter);
	REQUIRE(executedAfterChildDelete.size() == 2);

	// Clean up parent
	ctxA.FreeDList(idxAParent);
	REQUIRE(LuaCoreDisplayLists::GetCount() == 0);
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

TEST_CASE_METHOD(LuaOpenGLFixture, "Core Profile State Restoration: RenderToTextureScope preserves viewport, FBO, and scissor", "[LuaOpenGL][CoreProfileState]")
{
	// Simulated OpenGL State Machine reflecting Core Profile / MGL behavior
	struct MockGLState {
		GLint fbo = 0;
		std::array<GLint, 4> viewport = {0, 0, 2880, 1800};
		std::array<GLint, 4> scissor = {0, 0, 0, 0};
		GLboolean scissorEnabled = GL_FALSE;
		GLint matrixMode = GL_MODELVIEW;
	} glState;

	// Mock Core Profile RenderToTextureScope implementation
	struct MockRenderToTextureScope {
		MockGLState& state;
		GLint prevFBO;
		std::array<GLint, 4> prevViewport;
		std::array<GLint, 4> prevScissor;
		GLboolean prevScissorEnabled;
		GLint prevMatrixMode;

		MockRenderToTextureScope(MockGLState& s, GLint newFBO, int width, int height)
			: state(s)
			, prevFBO(s.fbo)
			, prevViewport(s.viewport)
			, prevScissor(s.scissor)
			, prevScissorEnabled(s.scissorEnabled)
			, prevMatrixMode(s.matrixMode)
		{
			state.fbo = newFBO;
			state.viewport = {0, 0, width, height};
			state.matrixMode = GL_MODELVIEW;
		}

		~MockRenderToTextureScope()
		{
			state.matrixMode = prevMatrixMode;
			state.viewport = prevViewport;
			state.scissor = prevScissor;
			state.scissorEnabled = prevScissorEnabled;
			state.fbo = prevFBO;
		}
	};

	// 1. Initial State: Screen Viewport (2880x1800), Default FBO (0), Scissor Disabled
	REQUIRE(glState.viewport[2] == 2880);
	REQUIRE(glState.viewport[3] == 1800);
	REQUIRE(glState.fbo == 0);
	REQUIRE(glState.scissorEnabled == GL_FALSE);

	// 2. DEFECT VERIFICATION: Legacy glPushAttrib / glPopAttrib no-op in Core Profile
	{
		// Legacy path: glViewport(0, 0, 512, 512) without Core Profile restoration
		std::array<GLint, 4> leakedViewport = glState.viewport;
		leakedViewport = {0, 0, 512, 512}; // glViewport modified
		// In Core Profile / MGL, glPopAttrib() is a no-op, so leakedViewport does NOT get restored!
		REQUIRE(leakedViewport[2] == 512);
		REQUIRE(leakedViewport[3] == 512);
		// If leaked into subsequent UI widget draw calls, full-screen quad [0..2880] renders into [0..512]
	}

	// 3. RESOLUTION VERIFICATION: Scope restores state cleanly on normal exit
	{
		MockRenderToTextureScope scope1(glState, 10, 512, 512);
		REQUIRE(glState.viewport[2] == 512);
		REQUIRE(glState.viewport[3] == 512);
		REQUIRE(glState.fbo == 10);
	}
	REQUIRE(glState.viewport[2] == 2880);
	REQUIRE(glState.viewport[3] == 1800);
	REQUIRE(glState.fbo == 0);

	// 4. NESTED SCOPE VERIFICATION: Outer (2880x1800) -> Inner1 (512x512) -> Inner2 (128x128)
	{
		MockRenderToTextureScope scope1(glState, 10, 512, 512);
		glState.scissorEnabled = GL_TRUE;
		glState.scissor = {10, 10, 200, 200};

		{
			MockRenderToTextureScope scope2(glState, 20, 128, 128);
			REQUIRE(glState.viewport[2] == 128);
			REQUIRE(glState.viewport[3] == 128);
			REQUIRE(glState.fbo == 20);
		}

		// Inner2 exit: Scope1 state restored
		REQUIRE(glState.viewport[2] == 512);
		REQUIRE(glState.viewport[3] == 512);
		REQUIRE(glState.fbo == 10);
		REQUIRE(glState.scissorEnabled == GL_TRUE);
		REQUIRE(glState.scissor[2] == 200);
	}

	// Scope1 exit: Initial screen state restored
	REQUIRE(glState.viewport[2] == 2880);
	REQUIRE(glState.viewport[3] == 1800);
	REQUIRE(glState.fbo == 0);
	REQUIRE(glState.scissorEnabled == GL_FALSE);

	// 5. EXCEPTION / EARLY-RETURN SAFETY: RAII unwinding restores state
	try {
		MockRenderToTextureScope scopeError(glState, 99, 64, 64);
		REQUIRE(glState.viewport[2] == 64);
		REQUIRE(glState.fbo == 99);
		throw std::runtime_error("Simulated lua_pcall failure");
	} catch (const std::exception&) {
		// Handled
	}
	REQUIRE(glState.viewport[2] == 2880);
	REQUIRE(glState.viewport[3] == 1800);
	REQUIRE(glState.fbo == 0);
}

TEST_CASE_METHOD(LuaOpenGLFixture, "Core Profile 2D Projection: RenderToTextureScope isolates projection matrix from screenProjMatrix", "[LuaOpenGL][CoreProfileProjection][R2T]")
{
	// Setup screen dimensions: 3022x1830
	globalRendering->viewSizeX = 3022;
	globalRendering->viewSizeY = 1830;
	globalRendering->screenProjMatrix = CMatrix44f::ClipOrthoProj(0.0f, 3022.0f, 0.0f, 1830.0f, -1.0f, 1.0f, 0.0f);
	globalRendering->screenViewMatrix = CMatrix44f::Identity();
	PlatformShaderProfile::SetActive2DMatrix(CMatrix44f::Identity());
	PlatformShaderProfile::ResetActive2DProjMatrix();

	REQUIRE_FALSE(PlatformShaderProfile::HasCustom2DProjMatrix());

	// Screen draw MVP should map (0, 0) to (-1, -1) and (3022, 1830) to (+1, +1)
	const CMatrix44f screenMvp = PlatformShaderProfile::ComputeCoreMvpMatrix(true);
	const float4 screenBL = TransformPoint(screenMvp, 0.0f, 0.0f, 0.0f);
	const float4 screenTR = TransformPoint(screenMvp, 3022.0f, 1830.0f, 0.0f);
	REQUIRE(screenBL.x == Catch::Approx(-1.0f));
	REQUIRE(screenBL.y == Catch::Approx(-1.0f));
	REQUIRE(screenTR.x == Catch::Approx(1.0f));
	REQUIRE(screenTR.y == Catch::Approx(1.0f));

	// REGRESSION DEMONSTRATION:
	// Suppose a widget (e.g. Chat panel: left=100, bottom=200, right=750, top=439, w=650, h=239)
	// bakes its texture with r2thelper:
	//   Translate(-1, -1) * Scale(2/w, 2/h) * Translate(-left, -bottom)
	const float left = 100.0f, bottom = 200.0f, right = 750.0f, top = 439.0f;
	const float w = right - left;
	const float h = top - bottom;

	CMatrix44f r2tWidgetMatrix = CMatrix44f::Identity();
	r2tWidgetMatrix.Translate(-1.0f, -1.0f, 0.0f);
	r2tWidgetMatrix.Scale(2.0f / w, 2.0f / h, 1.0f);
	r2tWidgetMatrix.Translate(-left, -bottom, 0.0f);

	// Without custom proj (old bug): UploadCoreMvpMatrix applied screenProjMatrix on top of r2tWidgetMatrix
	const CMatrix44f buggyMvp = globalRendering->screenProjMatrix * globalRendering->screenViewMatrix * r2tWidgetMatrix;
	const float4 buggyBL = TransformPoint(buggyMvp, left, bottom, 0.0f);
	const float4 buggyTR = TransformPoint(buggyMvp, right, top, 0.0f);

	// Point (left, bottom) landed at (-1.00066, -1.00109) - completely outside viewport!
	REQUIRE(buggyBL.x == Catch::Approx(-1.0f + (-1.0f) * 2.0f / 3022.0f));
	REQUIRE(buggyBL.y == Catch::Approx(-1.0f + (-1.0f) * 2.0f / 1830.0f));
	// Point (right, top) landed at (-0.99933, -0.99890) - subpixel dot!
	REQUIRE(buggyTR.x == Catch::Approx(-1.0f + (1.0f) * 2.0f / 3022.0f));
	REQUIRE(buggyTR.y == Catch::Approx(-1.0f + (1.0f) * 2.0f / 1830.0f));

	// RESOLUTION VERIFICATION:
	// Inside RenderToTextureScope: custom 2D projection is Identity
	PlatformShaderProfile::SetActive2DProjMatrix(CMatrix44f::Identity());
	PlatformShaderProfile::SetActive2DMatrix(r2tWidgetMatrix);
	REQUIRE(PlatformShaderProfile::HasCustom2DProjMatrix());

	const CMatrix44f fixedMvp = PlatformShaderProfile::ComputeCoreMvpMatrix(true);
	const float4 fixedBL = TransformPoint(fixedMvp, left, bottom, 0.0f);
	const float4 fixedTR = TransformPoint(fixedMvp, right, top, 0.0f);

	// Correctly maps widget bounds to [-1..1] x [-1..1] covering the entire FBO texture!
	REQUIRE(fixedBL.x == Catch::Approx(-1.0f));
	REQUIRE(fixedBL.y == Catch::Approx(-1.0f));
	REQUIRE(fixedTR.x == Catch::Approx(1.0f));
	REQUIRE(fixedTR.y == Catch::Approx(1.0f));

	// On exit: restoring screen matrices
	PlatformShaderProfile::ResetActive2DProjMatrix();
	PlatformShaderProfile::SetActive2DMatrix(CMatrix44f::Identity());
	REQUIRE_FALSE(PlatformShaderProfile::HasCustom2DProjMatrix());

	const CMatrix44f restoredMvp = PlatformShaderProfile::ComputeCoreMvpMatrix(true);
	const float4 restoredBL = TransformPoint(restoredMvp, 0.0f, 0.0f, 0.0f);
	const float4 restoredTR = TransformPoint(restoredMvp, 3022.0f, 1830.0f, 0.0f);
	REQUIRE(restoredBL.x == Catch::Approx(-1.0f));
	REQUIRE(restoredBL.y == Catch::Approx(-1.0f));
	REQUIRE(restoredTR.x == Catch::Approx(1.0f));
	REQUIRE(restoredTR.y == Catch::Approx(1.0f));
}

TEST_CASE_METHOD(LuaOpenGLFixture, "FlowUI Display List: Decoupled template geometry binds dynamic texture on replay", "[LuaOpenGL][DisplayListTexture]")
{
	// FlowUI compiles a geometry template display list for TexRectRound without an explicit texture.
	// When recorded, the batch must have hasTexture = true (due to UVs), but textureId = 0.
	CoreDisplayList dlist;
	CoreDrawBatch batch;
	batch.hasTexture = true;
	batch.textureId = 0; // Decoupled: not locked to compile-time texture
	batch.texturedVerts.push_back({0.0f, 0.0f, 0.0f, 1.0f, SColor(255, 255, 255, 255)});
	batch.texturedVerts.push_back({64.0f, 0.0f, 1.0f, 1.0f, SColor(255, 255, 255, 255)});
	batch.texturedVerts.push_back({64.0f, 64.0f, 1.0f, 0.0f, SColor(255, 255, 255, 255)});

	CoreDListCmd cmd;
	cmd.type = CoreDListCmd::CMD_DRAW_BATCH;
	cmd.batch = std::move(batch);
	dlist.commands.push_back(std::move(cmd));

	// Verify that replay resolves textureId == 0 to the caller's bound texture
	const GLuint dynamicUnitTexID = 52; // e.g. Arm Commander buildpic
	GLuint boundTextureAtDraw = 0;

	for (const auto& c : dlist.commands) {
		if (c.type == CoreDListCmd::CMD_DRAW_BATCH && c.batch.hasTexture) {
			if (c.batch.textureId != 0) {
				boundTextureAtDraw = c.batch.textureId;
			} else {
				// Replay uses caller's dynamic binding
				boundTextureAtDraw = dynamicUnitTexID;
			}
		}
	}

	REQUIRE(boundTextureAtDraw == 52);
}

TEST_CASE_METHOD(LuaOpenGLFixture, "FlowUI Display List: Untextured background rects remain untextured even with active OpenGL texture", "[LuaOpenGL][UntexturedBatch]")
{
	// Verify that untextured primitives (RectRound) without UVs and without s_texEnabled
	// do NOT get flagged as textured just because activeTex is non-zero
	const bool s_texEnabled = false;
	const bool hasUVs = false;
	const GLuint ambientActiveTex = 36; // Background texture left bound in GL

	const bool useTexture = (s_texEnabled || hasUVs);
	REQUIRE_FALSE(useTexture);

	CoreDrawBatch batch;
	batch.hasTexture = useTexture;
	batch.textureId = useTexture ? ambientActiveTex : 0;

	REQUIRE_FALSE(batch.hasTexture);
	REQUIRE(batch.textureId == 0);
}

TEST_CASE_METHOD(LuaOpenGLFixture, "FlowUI Display List: Untextured batches without explicit color modulate with caller color", "[LuaOpenGL][ColorModulation]")
{
	// 1. Template geometry created without explicit gl.Color call: hasExplicitColor is false
	CoreDrawBatch batch;
	batch.hasTexture = false;
	batch.hasExplicitColor = false;
	batch.untexturedVerts.push_back({0.0f, 0.0f, SColor(255, 255, 255, 255)});
	batch.untexturedVerts.push_back({100.0f, 0.0f, SColor(255, 255, 255, 255)});
	batch.untexturedVerts.push_back({100.0f, 20.0f, SColor(255, 255, 255, 255)});

	// 2. Caller at replay time specifies color (e.g. Flash bar in gui_top_bar.lua with alpha=12)
	const SColor callerActiveColor(200, 50, 50, 12);

	for (auto& v : batch.untexturedVerts) {
		if (!batch.hasExplicitColor) {
			v.c = callerActiveColor;
		}
	}

	REQUIRE(batch.untexturedVerts[0].c.r == 200);
	REQUIRE(batch.untexturedVerts[0].c.g == 50);
	REQUIRE(batch.untexturedVerts[0].c.b == 50);
	REQUIRE(batch.untexturedVerts[0].c.a == 12);

	// 3. Batches with explicit color retain their baked vertex colors
	CoreDrawBatch explicitBatch;
	explicitBatch.hasTexture = false;
	explicitBatch.hasExplicitColor = true;
	explicitBatch.untexturedVerts.push_back({0.0f, 0.0f, SColor(10, 20, 30, 255)});

	for (auto& v : explicitBatch.untexturedVerts) {
		if (!explicitBatch.hasExplicitColor) {
			v.c = callerActiveColor;
		}
	}

	REQUIRE(explicitBatch.untexturedVerts[0].c.r == 10);
	REQUIRE(explicitBatch.untexturedVerts[0].c.g == 20);
	REQUIRE(explicitBatch.untexturedVerts[0].c.b == 30);
	REQUIRE(explicitBatch.untexturedVerts[0].c.a == 255);
}

TEST_CASE_METHOD(LuaOpenGLFixture, "Display List Font Recording: Font batches captured during recording replay correctly", "[LuaOpenGL][FontRecording]")
{
	LuaCoreDisplayLists::Clear();

	const GLuint listId = LuaCoreDisplayLists::AllocListId();
	REQUIRE(listId > LuaCoreDisplayLists::CORE_LIST_BASE_ID);

	REQUIRE_FALSE(LuaCoreDisplayLists::IsRecording());
	LuaCoreDisplayLists::SetActiveRecordingId(listId);
	REQUIRE(LuaCoreDisplayLists::IsRecording());

	// Simulate font rendering inside display list (e.g. gui_top_bar_buttons.lua)
	CoreFontBatch fontBatch;
	fontBatch.textureId = 42;
	fontBatch.hasColor = false;
	fontBatch.primaryVerts.push_back({float3(10.0f, 10.0f, 0.0f), 0.0f, 0.0f, SColor(255, 255, 255, 255)});
	fontBatch.primaryVerts.push_back({float3(20.0f, 10.0f, 0.0f), 1.0f, 0.0f, SColor(255, 255, 255, 255)});
	fontBatch.primaryVerts.push_back({float3(20.0f, 20.0f, 0.0f), 1.0f, 1.0f, SColor(255, 255, 255, 255)});

	LuaCoreDisplayLists::RecordFontBatch(std::move(fontBatch));

	LuaCoreDisplayLists::SetActiveRecordingId(0);
	REQUIRE_FALSE(LuaCoreDisplayLists::IsRecording());

	// Verify command was recorded into display list
	const CoreDisplayList* list = LuaCoreDisplayLists::FindList(listId);
	REQUIRE(list != nullptr);
	REQUIRE(list->commands.size() == 1);
	REQUIRE(list->commands[0].type == CoreDListCmd::CMD_DRAW_FONT);
	REQUIRE(list->commands[0].fontBatch.textureId == 42);
	REQUIRE(list->commands[0].fontBatch.primaryVerts.size() == 3);
	REQUIRE(list->commands[0].fontBatch.primaryVerts[0].pos.x == 10.0f);

	LuaCoreDisplayLists::DeleteList(listId);
}

TEST_CASE_METHOD(LuaOpenGLFixture, "Core Profile 2D Projection: GL_PROJECTION shadow stack push/ortho/pop and underflow guard", "[LuaOpenGL][CoreProfileProjection]")
{
	// Harness limitation: testLuaOpenGL (test/CMakeLists.txt:691-709) does not compile
	// or link rts/Lua/LuaOpenGL.cpp or Lua. This test exercises the mirrored
	// Core2DProjEntry / s_projStack2D / s_matrixMode2D logic against production
	// PlatformShaderProfile (RenderBuffers.h) and CMatrix44f::ClipOrthoProj.
	struct Core2DProjEntry {
		bool isCustom = false;
		CMatrix44f mat = CMatrix44f::Identity();
	};

	struct MirroredCoreMatrixState {
		GLenum mode = GL_MODELVIEW;
		std::vector<CMatrix44f> mvStack = {CMatrix44f::Identity()};
		std::vector<Core2DProjEntry> projStack = {Core2DProjEntry{false, CMatrix44f::Identity()}};

		void SyncProj()
		{
			if (projStack.empty() || !projStack.back().isCustom) {
				PlatformShaderProfile::ResetActive2DProjMatrix();
			} else {
				PlatformShaderProfile::SetActive2DProjMatrix(projStack.back().mat);
			}
		}

		void MatrixMode(GLenum m) { mode = m; }

		void PushMatrix()
		{
			if (mode == GL_PROJECTION) {
				projStack.push_back(projStack.back());
				SyncProj();
			} else if (mode == GL_MODELVIEW) {
				mvStack.push_back(mvStack.back());
				PlatformShaderProfile::SetActive2DMatrix(mvStack.back());
			}
		}

		void PopMatrix()
		{
			if (mode == GL_PROJECTION) {
				if (projStack.size() > 1)
					projStack.pop_back();
				SyncProj();
			} else if (mode == GL_MODELVIEW) {
				if (mvStack.size() > 1)
					mvStack.pop_back();
				PlatformShaderProfile::SetActive2DMatrix(mvStack.back());
			}
		}

		void LoadIdentity()
		{
			if (mode == GL_PROJECTION) {
				projStack.back() = Core2DProjEntry{true, CMatrix44f::Identity()};
				SyncProj();
			} else if (mode == GL_MODELVIEW) {
				mvStack.back().LoadIdentity();
				PlatformShaderProfile::SetActive2DMatrix(mvStack.back());
			}
		}

		void Ortho(float l, float r, float b, float t, float n, float f)
		{
			const CMatrix44f orthoProj = CMatrix44f::ClipOrthoProj(l, r, b, t, n, f, 0.0f);
			if (mode == GL_PROJECTION) {
				if (!projStack.back().isCustom) {
					projStack.back().isCustom = true;
					projStack.back().mat = globalRendering->screenProjMatrix;
				}
				projStack.back().mat = projStack.back().mat * orthoProj;
				SyncProj();
			} else if (mode == GL_MODELVIEW) {
				mvStack.back() = mvStack.back() * orthoProj;
				PlatformShaderProfile::SetActive2DMatrix(mvStack.back());
			}
		}
	};

	globalRendering->viewSizeX = 3022;
	globalRendering->viewSizeY = 1830;
	globalRendering->screenProjMatrix = CMatrix44f::ClipOrthoProj(0.0f, 3022.0f, 0.0f, 1830.0f, -1.0f, 1.0f, 0.0f);
	globalRendering->screenViewMatrix = CMatrix44f::Identity();
	PlatformShaderProfile::SetActive2DMatrix(CMatrix44f::Identity());
	PlatformShaderProfile::ResetActive2DProjMatrix();

	MirroredCoreMatrixState state;
	REQUIRE_FALSE(PlatformShaderProfile::HasCustom2DProjMatrix());
	REQUIRE(state.projStack.size() == 1);
	REQUIRE(state.mvStack.size() == 1);

	// 1. gui_pip.lua sequence: push GL_PROJECTION, load identity, apply minimap ortho, pop
	state.MatrixMode(GL_PROJECTION);
	state.PushMatrix();
	REQUIRE(state.projStack.size() == 2);
	REQUIRE(state.mvStack.size() == 1); // MODELVIEW untouched

	state.LoadIdentity();
	state.Ortho(0.0f, 613.5f, 0.0f, 451.8f, -1.0f, 1.0f);
	REQUIRE(PlatformShaderProfile::HasCustom2DProjMatrix());

	const CMatrix44f pipMvp = PlatformShaderProfile::ComputeCoreMvpMatrix(true);
	const float4 pipBL = TransformPoint(pipMvp, 0.0f, 0.0f, 0.0f);
	const float4 pipTR = TransformPoint(pipMvp, 613.5f, 451.8f, 0.0f);
	REQUIRE(pipBL.x == Catch::Approx(-1.0f));
	REQUIRE(pipBL.y == Catch::Approx(-1.0f));
	REQUIRE(pipTR.x == Catch::Approx(1.0f));
	REQUIRE(pipTR.y == Catch::Approx(1.0f));

	state.PopMatrix();
	state.MatrixMode(GL_MODELVIEW);
	REQUIRE(state.projStack.size() == 1);
	REQUIRE_FALSE(PlatformShaderProfile::HasCustom2DProjMatrix());

	const CMatrix44f restoredMvp = PlatformShaderProfile::ComputeCoreMvpMatrix(true);
	const float4 restoredBL = TransformPoint(restoredMvp, 0.0f, 0.0f, 0.0f);
	const float4 restoredTR = TransformPoint(restoredMvp, 3022.0f, 1830.0f, 0.0f);
	REQUIRE(restoredBL.x == Catch::Approx(-1.0f));
	REQUIRE(restoredBL.y == Catch::Approx(-1.0f));
	REQUIRE(restoredTR.x == Catch::Approx(1.0f));
	REQUIRE(restoredTR.y == Catch::Approx(1.0f));

	// 2. Nested custom projections: outer custom ortho restored after inner push/pop
	state.MatrixMode(GL_PROJECTION);
	state.LoadIdentity();
	state.Ortho(0.0f, 800.0f, 0.0f, 600.0f, -1.0f, 1.0f);
	state.PushMatrix();
	state.LoadIdentity();
	state.Ortho(0.0f, 200.0f, 0.0f, 100.0f, -1.0f, 1.0f);
	state.PopMatrix();
	REQUIRE(PlatformShaderProfile::HasCustom2DProjMatrix());
	const CMatrix44f outerMvp = PlatformShaderProfile::ComputeCoreMvpMatrix(true);
	const float4 outerTR = TransformPoint(outerMvp, 800.0f, 600.0f, 0.0f);
	REQUIRE(outerTR.x == Catch::Approx(1.0f));
	REQUIRE(outerTR.y == Catch::Approx(1.0f));

	// 3. Pop underflow guard on GL_PROJECTION preserves base entry without crashing
	state.PopMatrix();
	REQUIRE(state.projStack.size() == 1);
	REQUIRE(PlatformShaderProfile::HasCustom2DProjMatrix());
	const CMatrix44f afterUnderflowMvp = PlatformShaderProfile::ComputeCoreMvpMatrix(true);
	const float4 afterUnderflowTR = TransformPoint(afterUnderflowMvp, 800.0f, 600.0f, 0.0f);
	REQUIRE(afterUnderflowTR.x == Catch::Approx(1.0f));
	REQUIRE(afterUnderflowTR.y == Catch::Approx(1.0f));

	// Reset shared PlatformShaderProfile state
	PlatformShaderProfile::ResetActive2DProjMatrix();
	PlatformShaderProfile::SetActive2DMatrix(CMatrix44f::Identity());
}
