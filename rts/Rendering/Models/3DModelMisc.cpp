#include "3DModelMisc.hpp"
#include "3DModelVAO.hpp"
#include "Rendering/GlobalRenderingInfo.h"

void S3DModelHelpers::BindLegacyAttrVBOs()
{
	if (globalRenderingInfo.glContextIsCore) {
		S3DModelVAO::GetInstance().Bind();
	} else {
		S3DModelVAO::GetInstance().BindLegacyVertexAttribsAndVBOs();
	}
}
void S3DModelHelpers::UnbindLegacyAttrVBOs()
{
	if (globalRenderingInfo.glContextIsCore) {
		S3DModelVAO::GetInstance().Unbind();
	} else {
		S3DModelVAO::GetInstance().UnbindLegacyVertexAttribsAndVBOs();
	}
}