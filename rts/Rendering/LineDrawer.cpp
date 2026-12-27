/* This file is part of the Spring engine (GPL v2 or later), see LICENSE.html */

// TODO: move this out of Sim, this is rendering code!

#include "LineDrawer.h"

#include <cmath>
#include <algorithm>

#include "Rendering/GlobalRendering.h"
#include "Rendering/GL/RenderBuffers.h"
#include "Game/UI/CommandColors.h"

CLineDrawer lineDrawer;


CLineDrawer::CLineDrawer()
	: lineStipple(false)
	, useColorRestarts(false)
	, useRestartColor(false)
	, restartAlpha(0.0f)
	, restartColor(NULL)
	, lastPos(ZeroVector)
	, lastColor(NULL)
	, stippleTimer(0.0f)
{
	lines.reserve(32);
	stippled.reserve(32);
}


void CLineDrawer::UpdateLineStipple()
{
	stippleTimer += (globalRendering->lastFrameTime * 0.001f * cmdColors.StippleSpeed());
	stippleTimer = std::fmod(stippleTimer, (16.0f / 20.0f));
}


void CLineDrawer::SetupLineStipple()
{
	const unsigned int stipPat = (0xffff & cmdColors.StipplePattern());
	if ((stipPat != 0x0000) && (stipPat != 0xffff)) {
		lineStipple = true;
	} else {
		lineStipple = false;
		return;
	}
	const unsigned int fullPat = (stipPat << 16) | (stipPat & 0x0000ffff);
	const int shiftBits = 15 - (int(stippleTimer * 20.0f) % 16);
	glLineStipple(cmdColors.StippleFactor(), (fullPat >> shiftBits));
}


void CLineDrawer::DrawAll()
{
	if (lines.empty() && stippled.empty())
		return;

	if (PlatformShaderProfile::RequiresCoreShaderHeader()) {
		auto& rb = RenderBuffer::GetTypedRenderBuffer<VA_TYPE_C>();
		bool hasAny = false;

		auto addPairs = [&](const std::vector<LinePair>& pairs) {
			for (const auto& lp : pairs) {
				const size_t numVerts = lp.verts.size() / 3;
				const size_t numCols = lp.colors.size() / 4;
				const size_t count = std::min(numVerts, numCols);
				if (count < 2)
					continue;

				if (lp.type == GL_LINES) {
					for (size_t i = 0; i + 1 < count; i += 2) {
						const SColor c0(
							static_cast<uint8_t>(std::clamp(lp.colors[i * 4 + 0], 0.0f, 1.0f) * 255.0f),
							static_cast<uint8_t>(std::clamp(lp.colors[i * 4 + 1], 0.0f, 1.0f) * 255.0f),
							static_cast<uint8_t>(std::clamp(lp.colors[i * 4 + 2], 0.0f, 1.0f) * 255.0f),
							static_cast<uint8_t>(std::clamp(lp.colors[i * 4 + 3], 0.0f, 1.0f) * 255.0f)
						);
						const SColor c1(
							static_cast<uint8_t>(std::clamp(lp.colors[(i + 1) * 4 + 0], 0.0f, 1.0f) * 255.0f),
							static_cast<uint8_t>(std::clamp(lp.colors[(i + 1) * 4 + 1], 0.0f, 1.0f) * 255.0f),
							static_cast<uint8_t>(std::clamp(lp.colors[(i + 1) * 4 + 2], 0.0f, 1.0f) * 255.0f),
							static_cast<uint8_t>(std::clamp(lp.colors[(i + 1) * 4 + 3], 0.0f, 1.0f) * 255.0f)
						);
						rb.AddLine(
							{ float3(lp.verts[i * 3 + 0], lp.verts[i * 3 + 1], lp.verts[i * 3 + 2]), c0 },
							{ float3(lp.verts[(i + 1) * 3 + 0], lp.verts[(i + 1) * 3 + 1], lp.verts[(i + 1) * 3 + 2]), c1 }
						);
						hasAny = true;
					}
				} else {
					for (size_t i = 0; i + 1 < count; ++i) {
						const SColor c0(
							static_cast<uint8_t>(std::clamp(lp.colors[i * 4 + 0], 0.0f, 1.0f) * 255.0f),
							static_cast<uint8_t>(std::clamp(lp.colors[i * 4 + 1], 0.0f, 1.0f) * 255.0f),
							static_cast<uint8_t>(std::clamp(lp.colors[i * 4 + 2], 0.0f, 1.0f) * 255.0f),
							static_cast<uint8_t>(std::clamp(lp.colors[i * 4 + 3], 0.0f, 1.0f) * 255.0f)
						);
						const SColor c1(
							static_cast<uint8_t>(std::clamp(lp.colors[(i + 1) * 4 + 0], 0.0f, 1.0f) * 255.0f),
							static_cast<uint8_t>(std::clamp(lp.colors[(i + 1) * 4 + 1], 0.0f, 1.0f) * 255.0f),
							static_cast<uint8_t>(std::clamp(lp.colors[(i + 1) * 4 + 2], 0.0f, 1.0f) * 255.0f),
							static_cast<uint8_t>(std::clamp(lp.colors[(i + 1) * 4 + 3], 0.0f, 1.0f) * 255.0f)
						);
						rb.AddLine(
							{ float3(lp.verts[i * 3 + 0], lp.verts[i * 3 + 1], lp.verts[i * 3 + 2]), c0 },
							{ float3(lp.verts[(i + 1) * 3 + 0], lp.verts[(i + 1) * 3 + 1], lp.verts[(i + 1) * 3 + 2]), c1 }
						);
						hasAny = true;
					}
				}
			}
		};

		addPairs(lines);
		addPairs(stippled);

		if (hasAny) {
			glDisable(GL_DEPTH_TEST);
			auto& shader = rb.GetShader();
			shader.Enable();
			PlatformShaderProfile::UploadCoreMvpMatrix(&shader, false);
			rb.DrawElements(GL_LINES);
			shader.Disable();
			glEnable(GL_DEPTH_TEST);
		}

		lines.clear();
		stippled.clear();
		return;
	}

	glEnableClientState(GL_VERTEX_ARRAY);
	glEnableClientState(GL_COLOR_ARRAY);

	glPushAttrib(GL_ENABLE_BIT);
	glDisable(GL_TEXTURE_2D);
	glDisable(GL_DEPTH_TEST);
	glDisable(GL_LINE_STIPPLE);

	for (int i = 0; i<lines.size(); ++i) {
		int size = lines[i].colors.size();
		if(size > 0) {
			glColorPointer(4, GL_FLOAT, 0, &lines[i].colors[0]);
			glVertexPointer(3, GL_FLOAT, 0, &lines[i].verts[0]);
			glDrawArrays(lines[i].type, 0, size/4);
		}
	}

	if (!stippled.empty()) {
		glEnable(GL_LINE_STIPPLE);
		for (int i = 0; i<stippled.size(); ++i) {
			int size = stippled[i].colors.size();
			if(size > 0) {
				glColorPointer(4, GL_FLOAT, 0, &stippled[i].colors[0]);
				glVertexPointer(3, GL_FLOAT, 0, &stippled[i].verts[0]);
				glDrawArrays(stippled[i].type, 0, size/4);
			}
		}
		glDisable(GL_LINE_STIPPLE);
	}

	glDisableClientState(GL_COLOR_ARRAY);
	glDisableClientState(GL_VERTEX_ARRAY);
	glPopAttrib();

	lines.clear();
	stippled.clear();
}
