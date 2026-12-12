/*
Capeesh Captions for OBS Studio
Copyright (C) 2026 Capeesh (https://capeesh.cc)

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.
*/

#include "caption-frame.hpp"

#include <obs.h>

#if defined(_WIN32)
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace capeesh {

namespace {

/*
 * The canvas functions arrived in OBS 31.1. Calling them directly would stop the plugin loading on older OBS
 * (Windows refuses a DLL that needs a missing function), so they're looked up while running instead.
 */
using EnumCanvases = void (*)(bool (*)(void *, obs_canvas_t *), void *);
using CanvasFlags = uint32_t (*)(const obs_canvas_t *);

void *libobsFunction(const char *name)
{
#if defined(_WIN32)
	HMODULE obs = GetModuleHandleW(L"obs.dll");
	return obs ? reinterpret_cast<void *>(GetProcAddress(obs, name)) : nullptr;
#else
	return dlsym(RTLD_DEFAULT, name);
#endif
}

CanvasFlags canvasFlags = nullptr;

bool countExtraCanvas(void *param, obs_canvas_t *canvas)
{
	const uint32_t flags = canvasFlags(canvas);
	// The main canvas, and previews / devices (ephemeral: not saved) don't count
	if (!(flags & MAIN) && !(flags & EPHEMERAL))
		(*static_cast<int *>(param))++;

	return true;
}

} // namespace

bool hasExtraCanvas()
{
	// Aitum Vertical (its module is "vertical-canvas")
	if (obs_get_module("vertical-canvas"))
		return true;

	// OBS 31.1+: a second canvas
	auto enumCanvases = reinterpret_cast<EnumCanvases>(libobsFunction("obs_enum_canvases"));
	canvasFlags = reinterpret_cast<CanvasFlags>(libobsFunction("obs_canvas_get_flags"));
	if (!enumCanvases || !canvasFlags)
		return false;

	int extra = 0;
	enumCanvases(countExtraCanvas, &extra);

	return extra > 0;
}

void captionFrameSize(int &width, int &height)
{
	if (hasExtraCanvas()) {
		width = SQUARE_SIZE;
		height = SQUARE_SIZE;
		return;
	}

	obs_video_info ovi = {};
	if (obs_get_video_info(&ovi) && ovi.output_width > 0 && ovi.output_height > 0) {
		width = (int)ovi.output_width;
		height = (int)ovi.output_height;
	} else {
		width = 1920;
		height = 1080;
	}
}

} // namespace capeesh
