/*
Capeesh Captions for OBS Studio
Copyright (C) 2026 Capeesh (https://capeesh.cc)

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.
*/

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace capeesh {

/*
 * Choosing what to transcribe by Audio Mixer input (Mic/Aux, Desktop Audio, …).
 *
 * A recording file doesn't keep each input separately: OBS mixes inputs into up to 6 audio tracks (each input's
 * tracks are ticked in Edit → Advanced Audio Properties) and records the tracks ticked in Settings → Output.
 * So the plugin finds a recorded track the chosen input is on, preferring one it has to itself, and transcribes
 * that track. If the input shares its track, the other inputs' sound is transcribed with it.
 */
struct AudioInput {
	std::string name;
	/* Tracks it's mixed into (bit 0 = track 1) */
	uint32_t tracks = 0;
};

/* The inputs that make sound (what the Audio Mixer lists), by name */
std::vector<AudioInput> audioInputs();

/* The tracks recordings include (bit 0 = track 1), from the current profile's output settings */
uint32_t recordedTracks();

struct TrackChoice {
	/* 1–6; 0 when the input isn't on any recorded track */
	int track = 0;
	/* Which audio stream of the recording file that is (0 = the first; files hold only the recorded tracks) */
	int stream = 0;
	/* Other inputs mixed into the same track */
	std::vector<std::string> sharedWith;
};

/* The track to transcribe for an input ("" = everything: the first recorded track) */
TrackChoice trackFor(const std::string &inputName);

} // namespace capeesh
