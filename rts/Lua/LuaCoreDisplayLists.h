/* This file is part of the Spring engine (GPL v2 or later), see LICENSE.html */

#pragma once

#include <vector>
#include <unordered_map>
#include <cstdint>
#include <atomic>
#include <mutex>
#include <utility>

#include "Rendering/GL/myGL.h"
#include "Rendering/GL/VertexArrayTypes.h"
#include "Lua/LuaDisplayLists.h"

struct CoreDrawBatch {
	bool hasTexture = false;
	bool hasExplicitColor = false;
	GLuint textureId = 0;
	std::vector<VA_TYPE_2DTC> texturedVerts;
	std::vector<VA_TYPE_2DC> untexturedVerts;
};

struct CoreFontBatch {
	GLuint textureId = 0;
	bool hasColor = false;
	CMatrix44f matrix = CMatrix44f::Identity();
	std::vector<VA_TYPE_TC> outlineVerts;
	std::vector<VA_TYPE_TC> primaryVerts;
};

struct CoreDListCmd {
	enum Type {
		CMD_DRAW_BATCH,
		CMD_BIND_TEXTURE,
		CMD_SET_BLENDING,
		CMD_PUSH_MATRIX,
		CMD_POP_MATRIX,
		CMD_TRANSLATE,
		CMD_SCALE,
		CMD_ROTATE,
		CMD_LOAD_IDENTITY,
		CMD_DRAW_FONT,
	} type = CMD_DRAW_BATCH;

	CoreDrawBatch batch;
	CoreFontBatch fontBatch;
	struct {
		GLuint target = GL_TEXTURE_2D;
		GLuint id = 0;
		bool enabled = false;
	} texture;
	struct {
		bool enabled = true;
		GLenum src = GL_SRC_ALPHA;
		GLenum dst = GL_ONE_MINUS_SRC_ALPHA;
	} blending;
	struct {
		float x = 0.0f, y = 0.0f, z = 0.0f;
		float angle = 0.0f;
	} transform;
};

struct CoreDisplayList {
	std::vector<CoreDListCmd> commands;
};

class LuaCoreDisplayLists {
public:
	static constexpr GLuint CORE_LIST_BASE_ID = 0x80000000;

	static GLuint AllocListId()
	{
		std::lock_guard<std::mutex> lock(GetMutex());
		GLuint& counter = GetCounterInternal();
		for (size_t attempts = 0; attempts < 0x7FFFFFFF; ++attempts) {
			if (counter == 0xFFFFFFFF)
				counter = CORE_LIST_BASE_ID;
			++counter;
			if (GetStorage().find(counter) == GetStorage().end()) {
				GetStorage().emplace(counter, CoreDisplayList{});
				return counter;
			}
		}
		return 0;
	}

	static void SetCounterForTest(GLuint val)
	{
		std::lock_guard<std::mutex> lock(GetMutex());
		GetCounterInternal() = val;
	}

	static void StoreList(GLuint id, CoreDisplayList&& list)
	{
		std::lock_guard<std::mutex> lock(GetMutex());
		GetStorage()[id] = std::move(list);
	}

	static const CoreDisplayList* FindList(GLuint id)
	{
		std::lock_guard<std::mutex> lock(GetMutex());
		const auto& map = GetStorage();
		auto it = map.find(id);
		if (it != map.end())
			return &it->second;
		return nullptr;
	}

	static CoreDisplayList* FindListMutable(GLuint id)
	{
		std::lock_guard<std::mutex> lock(GetMutex());
		auto& map = GetStorage();
		auto it = map.find(id);
		if (it != map.end())
			return &it->second;
		return nullptr;
	}

	static bool DeleteList(GLuint id)
	{
		std::lock_guard<std::mutex> lock(GetMutex());
		return GetStorage().erase(id) > 0;
	}

	static void AddCommand(GLuint id, CoreDListCmd&& cmd)
	{
		std::lock_guard<std::mutex> lock(GetMutex());
		auto& map = GetStorage();
		auto it = map.find(id);
		if (it != map.end()) {
			it->second.commands.push_back(std::move(cmd));
		}
	}

	static void Clear()
	{
		std::lock_guard<std::mutex> lock(GetMutex());
		GetStorage().clear();
	}

	static size_t GetCount()
	{
		std::lock_guard<std::mutex> lock(GetMutex());
		return GetStorage().size();
	}

	static const CoreDisplayList* ResolveList(const CLuaDisplayLists& ctxLists, unsigned int localIndex)
	{
		const unsigned int globalId = ctxLists.GetDList(localIndex);
		if (globalId <= CORE_LIST_BASE_ID)
			return nullptr;
		std::lock_guard<std::mutex> lock(GetMutex());
		const auto& map = GetStorage();
		auto it = map.find(globalId);
		if (it != map.end())
			return &it->second;
		return nullptr;
	}

	template <typename CmdHandler>
	static bool ExecuteCommands(const CLuaDisplayLists& ctxLists, unsigned int localIndex, CmdHandler&& handler)
	{
		const unsigned int globalId = ctxLists.GetDList(localIndex);
		if (globalId <= CORE_LIST_BASE_ID)
			return false;

		std::vector<CoreDListCmd> cmds;
		{
			std::lock_guard<std::mutex> lock(GetMutex());
			const auto& map = GetStorage();
			auto it = map.find(globalId);
			if (it == map.end())
				return false;
			cmds = it->second.commands;
		}
		for (const auto& cmd : cmds) {
			handler(cmd);
		}
		return true;
	}

	static void OnListFreed(unsigned int id)
	{
		if (id > CORE_LIST_BASE_ID) {
			DeleteList(id);
		}
	}

	static void InitCleanupHook()
	{
		CLuaDisplayLists::SetDeleteListCallback(OnListFreed);
	}

	static void SetActiveRecordingId(GLuint id)
	{
		std::lock_guard<std::mutex> lock(GetMutex());
		GetActiveRecordingIdInternal() = id;
	}

	static bool IsRecording()
	{
		std::lock_guard<std::mutex> lock(GetMutex());
		return GetActiveRecordingIdInternal() != 0;
	}

	static void RecordFontBatch(CoreFontBatch&& batch)
	{
		std::lock_guard<std::mutex> lock(GetMutex());
		const GLuint activeId = GetActiveRecordingIdInternal();
		if (activeId != 0) {
			auto& map = GetStorage();
			auto it = map.find(activeId);
			if (it != map.end()) {
				CoreDListCmd cmd;
				cmd.type = CoreDListCmd::CMD_DRAW_FONT;
				cmd.fontBatch = std::move(batch);
				it->second.commands.push_back(std::move(cmd));
			}
		}
	}

private:
	static std::mutex& GetMutex()
	{
		static std::mutex s_mutex;
		return s_mutex;
	}

	static GLuint& GetCounterInternal()
	{
		static GLuint counter = CORE_LIST_BASE_ID;
		return counter;
	}

	static GLuint& GetActiveRecordingIdInternal()
	{
		static GLuint activeId = 0;
		return activeId;
	}

	static std::unordered_map<GLuint, CoreDisplayList>& GetStorage()
	{
		static std::unordered_map<GLuint, CoreDisplayList> storage;
		return storage;
	}
};
