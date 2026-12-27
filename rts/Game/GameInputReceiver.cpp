/* This file is part of the Spring engine (GPL v2 or later), see LICENSE.html */


#include "GameInputReceiver.h"

#include "Game/Game.h"
#include "Game/GlobalUnsynced.h"
#include "Game/Players/PlayerHandler.h"
#include "Game/UI/KeyBindings.h"
#include "Game/UI/KeyCodes.h"
#include "Game/UI/KeySet.h"
#include "Game/UI/ScanCodes.h"
#include "Lua/LuaInputReceiver.h"
#include "Lua/LuaMenu.h"
#include "Lua/LuaUI.h"
#include <Rml/Backends/RmlUi_Backend.h>


#include "Game/Camera.h"
#include <SDL_keycode.h>

CGameInputReceiver::CGameInputReceiver()
: CInputReceiver(MANUAL)
{
}


CGameInputReceiver::~CGameInputReceiver() = default;

bool CGameInputReceiver::KeyPressed(int keyCode, int scanCode, bool isRepeat)
{
	if (!game->IsGameOver() && !isRepeat)
		playerHandler.Player(gu->myPlayerNum)->currentStats.keyPresses++;

	const CKeySet kc(keyCode, CKeySet::KSKeyCode);
	const CKeySet ks(scanCode, CKeySet::KSScanCode);

	curKeyCodeChain.push_back(kc, spring_gettime(), isRepeat);
	curScanCodeChain.push_back(ks, spring_gettime(), isRepeat);

	lastActionList = keyBindings.GetActionList(curKeyCodeChain, curScanCodeChain);

	const bool isArrowKey = (keyCode == SDLK_UP || keyCode == SDLK_DOWN ||
	                         keyCode == SDLK_LEFT || keyCode == SDLK_RIGHT);

	if (isArrowKey) {
		LOG_L(L_DEBUG, "[ArrowDiag::KeyPressed] sym=0x%X scan=0x%X isRepeat=%d #actions=%zu",
			keyCode, scanCode, isRepeat, lastActionList.size());
		for (const Action& a : lastActionList) {
			LOG_L(L_DEBUG, "[ArrowDiag::Action] '%s' boundWith='%s'", a.command.c_str(), a.boundWith.c_str());
		}
	}

	if (RmlGui::ProcessKeyPressed(keyCode, scanCode, isRepeat)) {
		if (isArrowKey) LOG_L(L_DEBUG, "[ArrowDiag::Consumed] Consumed by RmlGui!");
		return false;
	}

	if (gameTextInput.ConsumePressedKey(keyCode, scanCode, lastActionList)) {
		if (isArrowKey) LOG_L(L_DEBUG, "[ArrowDiag::Consumed] Consumed by gameTextInput (userWriting=%d)!", gameTextInput.userWriting);
		return false;
	}

	if (luaInputReceiver->KeyPressed(keyCode, scanCode, isRepeat)) {
		if (isArrowKey) LOG_L(L_DEBUG, "[ArrowDiag::Consumed] Consumed by luaInputReceiver (LuaUI/widgets)!");
		return false;
	}

	// try the input receivers
	for (CInputReceiver* recv: CInputReceiver::GetReceivers()) {
		if (recv != nullptr && recv->KeyPressed(keyCode, scanCode, isRepeat)) {
			if (isArrowKey) LOG_L(L_DEBUG, "[ArrowDiag::Consumed] Consumed by CInputReceiver!");
			return false;
		}
	}

	if (isArrowKey) {
		LOG_L(L_DEBUG, "[ArrowDiag::TryOnPressActions] Reached TryOnPressActions!");
	}

	const bool handled = TryOnPressActions(isRepeat);
	if (isArrowKey) {
		LOG_L(L_DEBUG, "[ArrowDiag::TryOnPressActions] Handled=%d, camMovState: fwd=%d bck=%d lft=%d rgt=%d",
			handled,
			camera->GetMovState()[CCamera::MOVE_STATE_FWD],
			camera->GetMovState()[CCamera::MOVE_STATE_BCK],
			camera->GetMovState()[CCamera::MOVE_STATE_LFT],
			camera->GetMovState()[CCamera::MOVE_STATE_RGT]);
	}

	return handled;
}

bool CGameInputReceiver::KeyReleased(int keyCode, int scanCode)
{
	const bool isArrowKey = (keyCode == SDLK_UP || keyCode == SDLK_DOWN ||
	                         keyCode == SDLK_LEFT || keyCode == SDLK_RIGHT);
	if (isArrowKey) {
		LOG_L(L_DEBUG, "[ArrowDiag::KeyReleased] sym=0x%X scan=0x%X", keyCode, scanCode);
	}

	if (RmlGui::ProcessKeyReleased(keyCode, scanCode)) {
		if (isArrowKey) LOG_L(L_DEBUG, "[ArrowDiag::ReleaseConsumed] by RmlGui!");
		return false;
	}

	if (gameTextInput.ConsumeReleasedKey(keyCode, scanCode)) {
		if (isArrowKey) LOG_L(L_DEBUG, "[ArrowDiag::ReleaseConsumed] by gameTextInput!");
		return false;
	}

	// update actionlist for lua consumer
	lastActionList = keyBindings.GetActionList(keyCode, scanCode);

	if (luaInputReceiver->KeyReleased(keyCode, scanCode)) {
		if (isArrowKey) LOG_L(L_DEBUG, "[ArrowDiag::ReleaseConsumed] by luaInputReceiver!");
		return false;
	}

	// try the input receivers
	for (CInputReceiver* recv: CInputReceiver::GetReceivers()) {
		if (recv != nullptr && recv->KeyReleased(keyCode, scanCode)) {
			if (isArrowKey) LOG_L(L_DEBUG, "[ArrowDiag::ReleaseConsumed] by CInputReceiver!");
			return false;
		}
	}

	for (const Action& action: lastActionList) {
		if (game->ActionReleased(action)) {
			if (isArrowKey) {
				LOG_L(L_DEBUG, "[ArrowDiag::ActionReleased] Action '%s' released, camMovState: fwd=%d bck=%d lft=%d rgt=%d",
					action.command.c_str(),
					camera->GetMovState()[CCamera::MOVE_STATE_FWD],
					camera->GetMovState()[CCamera::MOVE_STATE_BCK],
					camera->GetMovState()[CCamera::MOVE_STATE_LFT],
					camera->GetMovState()[CCamera::MOVE_STATE_RGT]);
			}
			return false;
		}
	}

	return false;
}


bool CGameInputReceiver::MousePress(int x, int y, int button)
{
	int keyCode = CKeyCodes::GetMouseButtonSymbol(button);
	int scanCode = CScanCodes::GetMouseButtonSymbol(button);

	const CKeySet kc(keyCode, CKeySet::KSKeyCode);
	const CKeySet ks(scanCode, CKeySet::KSScanCode);
	bool isRepeat = false;

	const auto now = spring_gettime();
	curKeyCodeChain.push_back(kc, now, isRepeat);
	curScanCodeChain.push_back(ks, now, isRepeat);

	lastActionList = keyBindings.GetActionList(curKeyCodeChain, curScanCodeChain);

	return TryOnPressActions(isRepeat);
}

void CGameInputReceiver::MouseRelease(int x, int y, int button)
{
	int keyCode = CKeyCodes::GetMouseButtonSymbol(button);
	int scanCode = CScanCodes::GetMouseButtonSymbol(button);

	// update actionlist for lua consumer
	lastActionList = keyBindings.GetActionList(keyCode, scanCode);

	for (const Action& action: lastActionList) {
		if (game->ActionReleased(action))
			return;
	}

	return;
}

bool CGameInputReceiver::TryOnPressActions(bool isRepeat)
{
	// try our list of actions
	for (const Action& action: lastActionList) {
		if (game->ActionPressed(action, isRepeat)) {
			return true;
		}
	}

	// maybe a widget is interested?
	// allowing all listeners to process for backwards compatibility.
	bool handled = false;

	if (luaUI != nullptr) {
		for (const Action& action: lastActionList) {
			handled |= luaUI->GotChatMsg(action.rawline, false);
		}
	}

	if (luaMenu != nullptr) {
		for (const Action& action: lastActionList) {
			handled |= luaMenu->GotChatMsg(action.rawline, false);
		}
	}

	return handled;
}
