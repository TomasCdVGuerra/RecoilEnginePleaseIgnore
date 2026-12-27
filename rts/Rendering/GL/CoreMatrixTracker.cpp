/* This file is part of the Spring engine (GPL v2 or later), see LICENSE.html */

#include "CoreMatrixTracker.h"
#include "Rendering/GlobalRenderingInfo.h"
#include "Rendering/GlobalRendering.h"
#include "System/Log/ILog.h"
#include <vector>
#include <cstring>

namespace CoreMatrixTracker {

static std::vector<CMatrix44f> modelviewStack;
static std::vector<CMatrix44f> projectionStack;
static std::vector<CMatrix44f> textureStack;
static GLenum matrixMode = GL_MODELVIEW;

static PFNGLGETFLOATVPROC real_glGetFloatv = nullptr;

static std::vector<CMatrix44f>& GetActiveStack() {
	if (modelviewStack.empty()) {
		modelviewStack.push_back(CMatrix44f());
		projectionStack.push_back(CMatrix44f());
		textureStack.push_back(CMatrix44f());
	}
	switch (matrixMode) {
		case GL_PROJECTION: return projectionStack;
		case GL_TEXTURE:    return textureStack;
		case GL_MODELVIEW:
		default:            return modelviewStack;
	}
}

const CMatrix44f& GetModelViewMatrix() {
	if (modelviewStack.empty()) {
		static const CMatrix44f ident;
		return ident;
	}
	return modelviewStack.back();
}

const CMatrix44f& GetProjectionMatrix() {
	if (projectionStack.empty()) {
		static const CMatrix44f ident;
		return ident;
	}
	return projectionStack.back();
}

static void APIENTRY Hook_glMatrixMode(GLenum mode) {
	matrixMode = mode;
}

static void APIENTRY Hook_glPushMatrix() {
	auto& stack = GetActiveStack();
	if (stack.size() < 64) {
		stack.push_back(stack.back());
	}
}

static void APIENTRY Hook_glPopMatrix() {
	auto& stack = GetActiveStack();
	if (stack.size() > 1) {
		stack.pop_back();
	}
}

static void APIENTRY Hook_glLoadIdentity() {
	auto& stack = GetActiveStack();
	stack.back().LoadIdentity();
}

static void APIENTRY Hook_glLoadMatrixf(const GLfloat* m) {
	if (!m) return;
	auto& stack = GetActiveStack();
	std::memcpy(&stack.back().m[0], m, 16 * sizeof(float));
}

static void APIENTRY Hook_glMultMatrixf(const GLfloat* m) {
	if (!m) return;
	auto& stack = GetActiveStack();
	CMatrix44f mat;
	std::memcpy(&mat.m[0], m, 16 * sizeof(float));
	stack.back() = stack.back() * mat;
}

static void APIENTRY Hook_glTranslatef(GLfloat x, GLfloat y, GLfloat z) {
	auto& stack = GetActiveStack();
	stack.back().Translate(x, y, z);
}

static void APIENTRY Hook_glScalef(GLfloat x, GLfloat y, GLfloat z) {
	auto& stack = GetActiveStack();
	stack.back().Scale(x, y, z);
}

static void APIENTRY Hook_glRotatef(GLfloat angle, GLfloat x, GLfloat y, GLfloat z) {
	auto& stack = GetActiveStack();
	stack.back().Rotate(angle * math::DEG_TO_RAD, float3(x, y, z));
}

static void APIENTRY Hook_glOrtho(GLdouble l, GLdouble r, GLdouble b, GLdouble t, GLdouble n, GLdouble f) {
	auto& stack = GetActiveStack();
	CMatrix44f mat = CMatrix44f::OrthoProj(l, r, b, t, n, f);
	stack.back() = stack.back() * mat;
}

static void APIENTRY Hook_glFrustum(GLdouble l, GLdouble r, GLdouble b, GLdouble t, GLdouble n, GLdouble f) {
	auto& stack = GetActiveStack();
	CMatrix44f mat = CMatrix44f::PerspProj(l, r, b, t, n, f);
	stack.back() = stack.back() * mat;
}

static void APIENTRY Hook_glGetFloatv(GLenum pname, GLfloat* params) {
	if (pname == GL_MODELVIEW_MATRIX) {
		std::memcpy(params, GetModelViewMatrix().m, 16 * sizeof(float));
		return;
	}
	if (pname == GL_PROJECTION_MATRIX) {
		std::memcpy(params, GetProjectionMatrix().m, 16 * sizeof(float));
		return;
	}
	if (real_glGetFloatv) {
		real_glGetFloatv(pname, params);
	}
}

void UploadActiveMatrices(unsigned int prog) {
	if (prog == 0) return;

	GLint locMV = glGetUniformLocation(prog, "recoil_ModelViewMatrix");
	if (locMV >= 0) {
		glUniformMatrix4fv(locMV, 1, GL_FALSE, GetModelViewMatrix().m);
	}
	GLint locMVInv = glGetUniformLocation(prog, "recoil_ModelViewMatrixInverse");
	if (locMVInv >= 0) {
		CMatrix44f inv = GetModelViewMatrix().Invert();
		glUniformMatrix4fv(locMVInv, 1, GL_FALSE, inv.m);
	}
	GLint locProj = glGetUniformLocation(prog, "recoil_ProjectionMatrix");
	if (locProj >= 0) {
		glUniformMatrix4fv(locProj, 1, GL_FALSE, GetProjectionMatrix().m);
	}
	GLint locProjInv = glGetUniformLocation(prog, "recoil_ProjectionMatrixInverse");
	if (locProjInv >= 0) {
		CMatrix44f inv = GetProjectionMatrix().Invert();
		glUniformMatrix4fv(locProjInv, 1, GL_FALSE, inv.m);
	}
	GLint locNorm = glGetUniformLocation(prog, "recoil_NormalMatrix");
	if (locNorm >= 0) {
		const CMatrix44f& mv = GetModelViewMatrix();
		CMatrix44f inv = mv.Invert();
		float norm[9] = {
			inv[0], inv[4], inv[8],
			inv[1], inv[5], inv[9],
			inv[2], inv[6], inv[10]
		};
		glUniformMatrix3fv(locNorm, 1, GL_FALSE, norm);
	}
	GLint locMVP = glGetUniformLocation(prog, "recoil_ModelViewProjectionMatrix");
	if (locMVP >= 0) {
		CMatrix44f mvp = GetProjectionMatrix() * GetModelViewMatrix();
		glUniformMatrix4fv(locMVP, 1, GL_FALSE, mvp.m);
	}
	GLint locMVPInv = glGetUniformLocation(prog, "recoil_ModelViewProjectionMatrixInverse");
	if (locMVPInv >= 0) {
		CMatrix44f mvp = GetProjectionMatrix() * GetModelViewMatrix();
		CMatrix44f inv = mvp.Invert();
		glUniformMatrix4fv(locMVPInv, 1, GL_FALSE, inv.m);
	}
}

void InstallHooks() {
	real_glGetFloatv = glad_glGetFloatv;

	glad_glMatrixMode = &Hook_glMatrixMode;
	glad_glPushMatrix = &Hook_glPushMatrix;
	glad_glPopMatrix = &Hook_glPopMatrix;
	glad_glLoadIdentity = &Hook_glLoadIdentity;
	glad_glLoadMatrixf = &Hook_glLoadMatrixf;
	glad_glMultMatrixf = &Hook_glMultMatrixf;
	glad_glTranslatef = &Hook_glTranslatef;
	glad_glScalef = &Hook_glScalef;
	glad_glRotatef = &Hook_glRotatef;
	glad_glOrtho = &Hook_glOrtho;
	glad_glFrustum = &Hook_glFrustum;
	glad_glGetFloatv = &Hook_glGetFloatv;
	LOG_L(L_INFO, "[CoreMatrixTracker] InstallHooks() executed successfully on Core Profile");
}

} // namespace CoreMatrixTracker
