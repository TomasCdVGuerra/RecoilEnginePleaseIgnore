/* This file is part of the Spring engine (GPL v2 or later), see LICENSE.html */

#include "Combiner.h"
#include "Game/GlobalUnsynced.h"
#include "Rendering/GlobalRendering.h"
#include "Rendering/Shaders/ShaderHandler.h"
#include "Rendering/Shaders/Shader.h"
#include "Rendering/GL/SubState.h"
#if defined(__APPLE__)
#include "Rendering/GL/RenderBuffers.h"
#endif
#include "Map/ReadMap.h"
#include "System/Exceptions.h"
#include "System/Config/ConfigHandler.h"
#include "System/Log/ILog.h"

#include "System/Misc/TracyDefs.h"


// set HighResInfoTexture, because games read that value
CONFIG(bool, HighResInfoTexture).defaultValue(true).deprecated(true);

CInfoTextureCombiner::CInfoTextureCombiner()
: CModernInfoTexture("info")
, disabled(true)
{
	texSize = int2(mapDims.pwr2mapx, mapDims.pwr2mapy);

	GL::TextureCreationParams tcp{
		.reqNumLevels = -1,
		.linearMipMapFilter = false,
		.linearTextureFilter = true,
		.wrapMirror = false
	};

	texture = GL::Texture2D(texSize, GL_RGB10_A2, tcp, false);

	if (FBO::IsSupported()) {
		fbo.Bind();
		fbo.AttachTexture(texture.GetId());
		/*bool status =*/ fbo.CheckStatus("CInfoTextureCombiner");
		glClearColor(0.5f, 0.5f, 0.5f, 1.0f);
		if (fbo.IsValid()) glClear(GL_COLOR_BUFFER_BIT);
		FBO::Unbind();

		// create mipmaps
		auto binding = texture.ScopedBind();
		texture.ProduceMipmaps();
	}

	shader = shaderHandler->CreateProgramObject("[CInfoTextureCombiner]", "CInfoTextureCombiner");

	if (!fbo.IsValid() /*|| !shader->IsValid()*/) { // don't check shader (it gets created/switched at runtime)
		throw opengl_error("");
	}

#if defined(__APPLE__)
	if (PlatformShaderProfile::RequiresCoreShaderHeader()) {
		const float isx = 2.0f * (mapDims.mapx / float(mapDims.pwr2mapx)) - 1.0f;
		const float isy = 2.0f * (mapDims.mapy / float(mapDims.pwr2mapy)) - 1.0f;

		// Two CCW triangles covering [-1, +isx] x [-1, +isy] with UVs [0, 1]^2.
		// Shader::GetAppleCompatHeader maps gl_Vertex -> loc 0, gl_MultiTexCoord0 -> loc 4.
		const float verts[6 * 4] = {
			-1.0f, -1.0f, 0.0f, 0.0f,
			 +isx, -1.0f, 1.0f, 0.0f,
			 +isx,  +isy, 1.0f, 1.0f,
			-1.0f, -1.0f, 0.0f, 0.0f,
			 +isx,  +isy, 1.0f, 1.0f,
			-1.0f,  +isy, 0.0f, 1.0f,
		};

		GLint prevVao = 0;
		GLint prevVbo = 0;
		glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &prevVao);
		glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &prevVbo);

		glGenVertexArrays(1, &coreQuadVao);
		glGenBuffers(1, &coreQuadVbo);
		glBindVertexArray(coreQuadVao);
		glBindBuffer(GL_ARRAY_BUFFER, coreQuadVbo);
		glBufferData(GL_ARRAY_BUFFER, sizeof(verts), verts, GL_STATIC_DRAW);

		glEnableVertexAttribArray(0);
		glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), reinterpret_cast<const void*>(0));
		glEnableVertexAttribArray(4);
		glVertexAttribPointer(4, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), reinterpret_cast<const void*>(2 * sizeof(float)));

		glBindVertexArray(static_cast<GLuint>(prevVao));
		glBindBuffer(GL_ARRAY_BUFFER, static_cast<GLuint>(prevVbo));
	}
#endif
}

CInfoTextureCombiner::~CInfoTextureCombiner()
{
	RECOIL_DETAILED_TRACY_ZONE;
#if defined(__APPLE__)
	if (coreQuadVbo != 0) {
		glDeleteBuffers(1, &coreQuadVbo);
		coreQuadVbo = 0;
	}
	if (coreQuadVao != 0) {
		glDeleteVertexArrays(1, &coreQuadVao);
		coreQuadVao = 0;
	}
#endif
	shaderHandler->ReleaseProgramObject("[CInfoTextureCombiner]", "CInfoTextureCombiner");
}


void CInfoTextureCombiner::SwitchMode(const std::string& name)
{
	RECOIL_DETAILED_TRACY_ZONE;
	if (name.empty()) {
		disabled = true;

		CreateShader(curMode = "", true);
		return;
	}

	// WTF? fully reloaded from disk on every switch?
	// TODO: allow "info:myluainfotex"
	// pathDrawer->UpdateExtraTexture(texDrawMode, starty, endy, offset, infoTexMem);
	switch (hashString(name.c_str())) {
		case hashString("los"     ): { disabled = !CreateShader("shaders/GLSL/infoLOS.lua"   , true, float4(0.5f, 0.5f, 0.5f, 1.0f)); } break;
		case hashString("metal"   ): { disabled = !CreateShader("shaders/GLSL/infoMetal.lua" , true, float4(0.0f, 0.0f, 0.0f, 1.0f)); } break;
		case hashString("height"  ): { disabled = !CreateShader("shaders/GLSL/infoHeight.lua"                                      ); } break;
		case hashString("path"    ): { disabled = !CreateShader("shaders/GLSL/infoPath.lua"                                        ); } break;
		case hashString("heat"    ): [[fallthrough]];/*TODO ?*/
		case hashString("flow"    ): [[fallthrough]];/*TODO ?*/
		case hashString("pathcost"): [[fallthrough]];/*TODO ?*/
		default                    : { disabled = !CreateShader(name                                                               ); } break;
	}

	curMode = (disabled) ? "" : name;
}


bool CInfoTextureCombiner::CreateShader(const std::string& filename, const bool clear, const float4 clearColor)
{
	RECOIL_DETAILED_TRACY_ZONE;
	if (clear) {
		// clear
		fbo.Bind();
		glClearColor(clearColor.r, clearColor.g, clearColor.b, clearColor.a);
		if (fbo.IsValid()) glClear(GL_COLOR_BUFFER_BIT);
		FBO::Unbind();

		// create mipmaps
		auto binding = texture.ScopedBind();
		texture.ProduceMipmaps();
	}

	if (filename.empty())
		return false;

	shader->Release();
	return shader->LoadFromLua(filename);
}


void CInfoTextureCombiner::Update()
{
	RECOIL_DETAILED_TRACY_ZONE;

	using namespace GL::State;
	auto state = GL::SubState(
		Blending(GL_TRUE),
		ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE)
	);

	fbo.Bind();
	glViewport(0,0, texSize.x, texSize.y);

	shader->BindTextures();
	shader->Enable();
	shader->SetUniform("time", gu->gameTime);

#if defined(__APPLE__)
	if (PlatformShaderProfile::RequiresCoreShaderHeader()) {
		const GLboolean prevDepthTest = glIsEnabled(GL_DEPTH_TEST);
		const GLboolean prevCullFace = glIsEnabled(GL_CULL_FACE);
		const GLboolean prevScissorTest = glIsEnabled(GL_SCISSOR_TEST);
		GLint prevBlendSrcRGB = GL_ONE;
		GLint prevBlendDstRGB = GL_ZERO;
		GLint prevBlendSrcAlpha = GL_ONE;
		GLint prevBlendDstAlpha = GL_ZERO;
		GLint prevBlendEqRGB = GL_FUNC_ADD;
		GLint prevBlendEqAlpha = GL_FUNC_ADD;
		GLint prevVao = 0;
		glGetIntegerv(GL_BLEND_SRC_RGB, &prevBlendSrcRGB);
		glGetIntegerv(GL_BLEND_DST_RGB, &prevBlendDstRGB);
		glGetIntegerv(GL_BLEND_SRC_ALPHA, &prevBlendSrcAlpha);
		glGetIntegerv(GL_BLEND_DST_ALPHA, &prevBlendDstAlpha);
		glGetIntegerv(GL_BLEND_EQUATION_RGB, &prevBlendEqRGB);
		glGetIntegerv(GL_BLEND_EQUATION_ALPHA, &prevBlendEqAlpha);
		glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &prevVao);

		glDisable(GL_DEPTH_TEST);
		glDisable(GL_CULL_FACE);
		glDisable(GL_SCISSOR_TEST);
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		glBlendEquation(GL_FUNC_ADD);

		glBindVertexArray(coreQuadVao);
		glDrawArrays(GL_TRIANGLES, 0, 6);
		glBindVertexArray(static_cast<GLuint>(prevVao));

		glBlendFuncSeparate(
			static_cast<GLenum>(prevBlendSrcRGB),
			static_cast<GLenum>(prevBlendDstRGB),
			static_cast<GLenum>(prevBlendSrcAlpha),
			static_cast<GLenum>(prevBlendDstAlpha)
		);
		glBlendEquationSeparate(
			static_cast<GLenum>(prevBlendEqRGB),
			static_cast<GLenum>(prevBlendEqAlpha)
		);
		if (prevScissorTest)
			glEnable(GL_SCISSOR_TEST);
		if (prevCullFace)
			glEnable(GL_CULL_FACE);
		if (prevDepthTest)
			glEnable(GL_DEPTH_TEST);
	} else {
		const float isx = 2.0f * (mapDims.mapx / float(mapDims.pwr2mapx)) - 1.0f;
		const float isy = 2.0f * (mapDims.mapy / float(mapDims.pwr2mapy)) - 1.0f;

		// need to keep this old nonsence intact to keep Lua shaders compatible
		glBegin(GL_QUADS);
			glTexCoord2f(0.f, 0.f); glVertex2f(-1.f, -1.f);
			glTexCoord2f(0.f, 1.f); glVertex2f(-1.f, +isy);
			glTexCoord2f(1.f, 1.f); glVertex2f(+isx, +isy);
			glTexCoord2f(1.f, 0.f); glVertex2f(+isx, -1.f);
		glEnd();
	}
#else
	const float isx = 2.0f * (mapDims.mapx / float(mapDims.pwr2mapx)) - 1.0f;
	const float isy = 2.0f * (mapDims.mapy / float(mapDims.pwr2mapy)) - 1.0f;

	// need to keep this old nonsence intact to keep Lua shaders compatible
	glBegin(GL_QUADS);
		glTexCoord2f(0.f, 0.f); glVertex2f(-1.f, -1.f);
		glTexCoord2f(0.f, 1.f); glVertex2f(-1.f, +isy);
		glTexCoord2f(1.f, 1.f); glVertex2f(+isx, +isy);
		glTexCoord2f(1.f, 0.f); glVertex2f(+isx, -1.f);
	glEnd();
#endif

	shader->Disable();
	shader->UnbindTextures();

	globalRendering->LoadViewport();
	FBO::Unbind();

	state.pop();
	// create mipmaps
	auto binding = texture.ScopedBind();
	texture.ProduceMipmaps();
}
