/* This file is part of the Spring engine (GPL v2 or later), see LICENSE.html */

#pragma once

#include <vector>
#include <unordered_map>
#include <cstdint>
#include <atomic>
#include <utility>

#include "Rendering/GL/myGL.h"
#include "Rendering/GL/VertexArrayTypes.h"
#include "Lua/LuaDisplayLists.h"

struct CoreDrawBatch {
	bool hasTexture = false;
	GLuint textureId = 0;
	std::vector<VA_TYPE_2DTC> texturedVerts;
	std::vector<VA_TYPE_2DC> untexturedVerts;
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
	} type = CMD_DRAW_BATCH;

	CoreDrawBatch batch;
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
		static std::atomic<GLuint> counter{CORE_LIST_BASE_ID};
		return ++counter;
	}

	static void StoreList(GLuint id, CoreDisplayList&& list)
	{
		GetStorage()[id] = std::move(list);
	}

	static const CoreDisplayList* FindList(GLuint id)
	{
		const auto& map = GetStorage();
		auto it = map.find(id);
		if (it != map.end())
			return &it->second;
		return nullptr;
	}

	static CoreDisplayList* FindListMutable(GLuint id)
	{
		auto& map = GetStorage();
		auto it = map.find(id);
		if (it != map.end())
			return &it->second;
		return nullptr;
	}

	static bool DeleteList(GLuint id)
	{
		return GetStorage().erase(id) > 0;
	}

	static void AddCommand(GLuint id, CoreDListCmd&& cmd)
	{
		auto* list = FindListMutable(id);
		if (list != nullptr) {
			list->commands.push_back(std::move(cmd));
		}
	}

	static void Clear()
	{
		GetStorage().clear();
	}

	static size_t GetCount()
	{
		return GetStorage().size();
	}

	static const CoreDisplayList* ResolveList(const CLuaDisplayLists& ctxLists, unsigned int localIndex)
	{
		const unsigned int globalId = ctxLists.GetDList(localIndex);
		if (globalId <= CORE_LIST_BASE_ID)
			return nullptr;
		return FindList(globalId);
	}

	template <typename CmdHandler>
	static bool ExecuteCommands(const CLuaDisplayLists& ctxLists, unsigned int localIndex, CmdHandler&& handler)
	{
		const CoreDisplayList* list = ResolveList(ctxLists, localIndex);
		if (list == nullptr)
			return false;
		for (const auto& cmd : list->commands) {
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

private:
	static std::unordered_map<GLuint, CoreDisplayList>& GetStorage()
	{
		static std::unordered_map<GLuint, CoreDisplayList> storage;
		return storage;
	}
};
