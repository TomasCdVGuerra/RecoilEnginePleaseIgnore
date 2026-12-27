/* This file is part of the Spring engine (GPL v2 or later), see LICENSE.html */

#pragma once

#include "Rendering/GL/myGL.h"
#include "System/Matrix44f.h"

namespace CoreMatrixTracker {
	void InstallHooks();
	const CMatrix44f& GetModelViewMatrix();
	const CMatrix44f& GetProjectionMatrix();
	void UploadActiveMatrices(unsigned int prog);
}
