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

/* What was read from a recording, and where its audio went */
struct RecordingAudio {
	bool ok = false;
	std::string error;

	/* The recording's picture (0 when it has none, e.g. an audio file) */
	int width = 0;
	int height = 0;
	/* Frame rate as a fraction ("60/1", "30000/1001"); "" when unknown */
	std::string fps;
	double durationSeconds = 0;

	/* How many audio streams (tracks) the file has, and which one was taken (0 = the first) */
	int audioStreams = 0;
	int takenStream = 0;
};

/*
 * Copies one audio stream of a recording into a Matroska audio file (.mka), without re-encoding: quick, and
 * exactly the recorded sound. `stream` counts audio streams only (0 = the first); if the file has fewer, the
 * first is used. Also reads the recording's size, frame rate and length. Uses the FFmpeg libraries OBS ships.
 */
RecordingAudio extractAudio(const std::string &recording, int stream, const std::string &output);

} // namespace capeesh
