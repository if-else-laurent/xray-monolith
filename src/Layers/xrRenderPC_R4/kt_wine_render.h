#pragma once

// kt [wine] #925: module A in xrRender_R4, see kt_wine_render.cpp.
namespace kt_wine
{
// tess: whether tessellation is on - as the setting says, or off under Wine.
BOOL render_tessellation(BOOL setting);
} // namespace kt_wine
