/* This file is part of the Spring engine (GPL v2 or later), see LICENSE.html */

#include "System/Platform/WindowManagerHelper.h"
#include "System/Log/ILog.h"
#include <SDL_video.h>
#include <SDL_hints.h>
#include <SDL_version.h>
#include <SDL_syswm.h>
#include <objc/objc.h>
#include <objc/message.h>
#include <objc/runtime.h>


namespace WindowManagerHelper {

void BlockCompositing(SDL_Window* window)
{
	//FIXME implement?
}


int GetWindowState(SDL_Window* window)
{
	return SDL_GetWindowFlags(window);
}


void SetWindowResizable(SDL_Window* window, bool resizable)
{
	//FIXME implement?
}

void MakeWindowActive(SDL_Window* window)
{
	if (window == nullptr)
		return;

	SDL_version sdlVer;
	SDL_GetVersion(&sdlVer);
	const char* bgHint = SDL_GetHint("SDL_MAC_BACKGROUND_APP");
	if (bgHint == nullptr)
		bgHint = SDL_GetHint("SDL_HINT_MAC_BACKGROUND_APP");
	const Uint32 winFlagsBefore = SDL_GetWindowFlags(window);

	// 1. Transform process to regular foreground GUI application and activate
	Class nsAppClass = objc_getClass("NSApplication");
	if (nsAppClass != nullptr) {
		id app = ((id (*)(id, SEL))objc_msgSend)((id)nsAppClass, sel_registerName("sharedApplication"));
		if (app != nullptr) {
			// NSApplicationActivationPolicyRegular = 0
			((void (*)(id, SEL, long))objc_msgSend)(app, sel_registerName("setActivationPolicy:"), 0L);
			// [app activateIgnoringOtherApps:YES]
			((void (*)(id, SEL, BOOL))objc_msgSend)(app, sel_registerName("activateIgnoringOtherApps:"), (BOOL)YES);
		}
	}

	// 2. Bring native Cocoa window to front and make key
	SDL_SysWMinfo info;
	SDL_VERSION(&info.version);
	if (SDL_GetWindowWMInfo(window, &info) && info.subsystem == SDL_SYSWM_COCOA) {
		id nswindow = (id)info.info.cocoa.window;
		if (nswindow != nullptr) {
			((void (*)(id, SEL, id))objc_msgSend)(nswindow, sel_registerName("makeKeyAndOrderFront:"), nil);
			((void (*)(id, SEL, id))objc_msgSend)(nswindow, sel_registerName("orderFrontRegardless"), nil);
		}
	}

	// 3. Platform state diagnostics
	id app = ((id (*)(id, SEL))objc_msgSend)((id)objc_getClass("NSApplication"), sel_registerName("sharedApplication"));
	BOOL isAppActive = (app != nullptr) ? ((BOOL (*)(id, SEL))objc_msgSend)(app, sel_registerName("isActive")) : (BOOL)NO;
	BOOL isKeyWindow = (BOOL)NO;
	if (SDL_GetWindowWMInfo(window, &info) && info.subsystem == SDL_SYSWM_COCOA) {
		id nswindow = (id)info.info.cocoa.window;
		if (nswindow != nullptr) {
			isKeyWindow = ((BOOL (*)(id, SEL))objc_msgSend)(nswindow, sel_registerName("isKeyWindow"));
		}
	}
	const Uint32 winFlagsAfter = SDL_GetWindowFlags(window);

	LOG_L(L_DEBUG, "[MacActivation] SDL %u.%u.%u, bgHint='%s', SDL_INPUT_FOCUS=%d (flags=0x%X -> 0x%X), NSApp.isActive=%d, window.isKey=%d",
		sdlVer.major, sdlVer.minor, sdlVer.patch,
		bgHint ? bgHint : "NULL",
		(winFlagsAfter & SDL_WINDOW_INPUT_FOCUS) != 0,
		winFlagsBefore, winFlagsAfter,
		isAppActive, isKeyWindow);
}

}; // namespace WindowManagerHelper
