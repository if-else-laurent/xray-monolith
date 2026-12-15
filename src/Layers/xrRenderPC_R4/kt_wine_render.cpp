#include "stdafx.h"

// kt [wine] #925: tess - no tessellation under Wine (was 01e5a4dd2 of layer A).
//
// Under Wine with DXMT a tessellated model (material models\model_pn: most mutants, parts of
// stalkers) leaves no colour but fills the depth buffer in front of the camera, and whatever
// the frame draws after it is gone: the rest of the living, the hands, the grass. The setting
// is on by default, so it is not trusted there. DXMT is not told from DXVK (no Linux builds
// for now, the user 15.12). On Windows the setting is kept as Monolith has it.

#include "../../xrCore/kt_env.h"
#include "kt_wine_render.h"

BOOL kt_wine::render_tessellation(BOOL setting)
{
	if (!kt::wine("tess"))
		return setting;

	if (setting)
		Msg("* kt [wine] tess: tessellation is switched off under Wine, its draws hide the rest of the frame there");
	return FALSE;
}
