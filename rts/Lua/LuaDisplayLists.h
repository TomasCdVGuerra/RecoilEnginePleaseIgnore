/* This file is part of the Spring engine (GPL v2 or later), see LICENSE.html */

#ifndef LUA_DISPLAY_LISTS_H
#define LUA_DISPLAY_LISTS_H

#include <vector>
#include <atomic>

#include "Rendering/GL/MatrixStateTracker.h"

class CLuaDisplayLists {
	public:
		using DeleteListCallback = void (*)(unsigned int id);
		static void SetDeleteListCallback(DeleteListCallback cb) { s_deleteListCallback.store(cb, std::memory_order_release); }
		static DeleteListCallback GetDeleteListCallback() { return s_deleteListCallback.load(std::memory_order_acquire); }

		CLuaDisplayLists() { Clear(); }
		~CLuaDisplayLists() {
			Clear();
		}

		void Clear() {
			DeleteListCallback cb = s_deleteListCallback.load(std::memory_order_acquire);
			for (size_t i = 1; i < active.size(); i++) {
				if (active[i].id != 0) {
					if (cb != nullptr)
						cb(active[i].id);
					if (active[i].id < 0x80000000)
						glDeleteLists(active[i].id, 1);
				}
			}
			unused.clear();
			active.clear();
			active.push_back(DLdata(0));
		}

		unsigned int GetCount() const { return active.size(); }
		
		GLuint GetDList(unsigned int index) const
		{
			if (index < active.size())
				return active[index].id;

			return 0;
		}

		SMatrixStateData GetMatrixState(unsigned int index) const
		{
			if (index < active.size())
				return active[index].matData;

			return SMatrixStateData();
		}

		unsigned int NewDList(GLuint dlist, SMatrixStateData& m)
		{
			if (dlist == 0)
				return 0;

			if (!unused.empty()) {
				const unsigned int index = unused[unused.size() - 1];
				active[index] = DLdata(dlist, m);
				unused.pop_back();
				return index;
			}
			active.push_back(DLdata(dlist, m));
			return active.size() - 1;
		}
				
		void FreeDList(unsigned int index)
		{
			if ((index < active.size()) && (active[index].id != 0)) {
				DeleteListCallback cb = s_deleteListCallback.load(std::memory_order_acquire);
				if (cb != nullptr)
					cb(active[index].id);
				active[index] = DLdata(0);
				unused.push_back(index);
			}
		}

	private:
		struct DLdata {
			DLdata(int i): id(i) {}
			DLdata(int i, SMatrixStateData &m): id(i), matData(m) {}
			GLuint id;
			SMatrixStateData matData;
		};
		std::vector<DLdata> active;
		std::vector<unsigned int> unused; // references slots in active
		inline static std::atomic<DeleteListCallback> s_deleteListCallback{nullptr};
};


#endif /* LUA_DISPLAY_LISTS_H */
