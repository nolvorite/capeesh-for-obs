/*
Capeesh Captions for OBS Studio
Copyright (C) 2026 Capeesh (https://capeesh.cc)

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.
*/

#pragma once

#include <string>

namespace capeesh {

/*
 * The Capeesh website the plugin talks to unless the panel's Advanced → Server says otherwise. Set when building
 * (CMake: CAPEESH_DEFAULT_SERVER): https://capeesh.cc for releases (GitHub builds), the local test copy in
 * CMakeUserPresets.json for your own builds.
 */
#ifndef CAPEESH_DEFAULT_SERVER
#define CAPEESH_DEFAULT_SERVER "https://capeesh.cc"
#endif
inline constexpr const char *DEFAULT_SERVER = CAPEESH_DEFAULT_SERVER;

/*
 * The panel's choices, saved as JSON in OBS's config folder for this plugin
 * (e.g. %APPDATA%\obs-studio\plugin_config\capeesh-captions\settings.json).
 * The API key and secret are NOT kept here: see credentials.hpp.
 */
struct Settings {
	/* The Capeesh website the plugin talks to (change it to test against a local copy) */
	std::string server = DEFAULT_SERVER;

	/*
	 * The panel's on/off switch. Off: nothing is captioned automatically (recordings and replay clips are left
	 * alone, nothing is uploaded or charged); "Caption Last Recording" and "Caption A File…" still work.
	 */
	bool enabled = true;

	/* What starts captioning (only while enabled) */
	bool onRecordingStop = true;
	bool onReplaySaved = false;

	/* When a caption video is saved: open its folder with the file selected */
	bool openFolderWhenDone = true;

	/* After the audio is uploaded: "render" (make the caption video and save it next to the
	   recording) or "editor" (open the draft in the Capeesh editor in the browser) */
	std::string afterUpload = "render";

	/* The caption video's format: "green_mp4", "transparent_mov" or "transparent_webm" */
	std::string format = "green_mp4";

	/* Spoken language (a Deepgram code from the website's list, e.g. "en", "tl", "multi") */
	std::string language = "en";

	/*
	 * The Audio Mixer input to transcribe, by name ("" = everything in the recording). The recording's track
	 * that input is on is what gets transcribed (audio-inputs.hpp).
	 */
	std::string audioInput;

	static Settings load();
	void save() const;
};

/* The server address without a trailing slash */
std::string trimmedServer(const std::string &server);

} // namespace capeesh
