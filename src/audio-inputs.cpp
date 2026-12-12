/*
Capeesh Captions for OBS Studio
Copyright (C) 2026 Capeesh (https://capeesh.cc)

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.
*/

#include "audio-inputs.hpp"

#include <cstring>

#include <obs-frontend-api.h>
#include <obs.h>
#include <util/config-file.h>

namespace capeesh {

namespace {

bool collectInput(void *param, obs_source_t *source)
{
	if (obs_source_get_type(source) != OBS_SOURCE_TYPE_INPUT)
		return true;
	if (!(obs_source_get_output_flags(source) & OBS_SOURCE_AUDIO))
		return true;

	const char *name = obs_source_get_name(source);
	if (!name || !*name)
		return true;

	AudioInput input;
	input.name = name;
	input.tracks = obs_source_get_audio_mixers(source);
	static_cast<std::vector<AudioInput> *>(param)->push_back(input);

	return true;
}

bool equals(const char *a, const char *b)
{
	return a && b && strcmp(a, b) == 0;
}

int countBits(uint32_t value)
{
	int count = 0;
	for (; value; value &= value - 1)
		count++;

	return count;
}

} // namespace

std::vector<AudioInput> audioInputs()
{
	std::vector<AudioInput> inputs;
	obs_enum_sources(collectInput, &inputs);

	// Desktop Audio, Mic/Aux…: the global audio devices (Settings → Audio) aren't always in obs_enum_sources
	for (uint32_t channel = 1; channel <= 6; channel++) {
		obs_source_t *source = obs_get_output_source(channel);
		if (!source)
			continue;
		const char *name = obs_source_get_name(source);
		bool listed = false;
		for (const AudioInput &input : inputs)
			listed = listed || input.name == (name ? name : "");
		if (!listed && name && *name)
			inputs.push_back({name, obs_source_get_audio_mixers(source)});
		obs_source_release(source);
	}

	return inputs;
}

uint32_t recordedTracks()
{
	config_t *profile = obs_frontend_get_profile_config();
	if (!profile)
		return 1;

	uint32_t tracks = 1;
	if (equals(config_get_string(profile, "Output", "Mode"), "Advanced")) {
		const char *type = config_get_string(profile, "AdvOut", "RecType");
		const char *format = config_get_string(profile, "AdvOut", "RecFormat2");
		if (equals(type, "FFmpeg")) {
			tracks = (uint32_t)config_get_int(profile, "AdvOut", "FFAudioMixes");
		} else if (equals(format, "flv")) {
			const int track = (int)config_get_int(profile, "AdvOut", "FLVTrack");
			tracks = track >= 1 && track <= 6 ? 1u << (track - 1) : 1;
		} else {
			tracks = (uint32_t)config_get_int(profile, "AdvOut", "RecTracks");
		}
	} else {
		// Simple mode: "Same as stream" quality and FLV record one track
		const char *quality = config_get_string(profile, "SimpleOutput", "RecQuality");
		const char *format = config_get_string(profile, "SimpleOutput", "RecFormat2");
		if (!equals(quality, "Stream") && !equals(format, "flv"))
			tracks = (uint32_t)config_get_int(profile, "SimpleOutput", "RecTracks");
	}

	tracks &= 0x3F;

	return tracks ? tracks : 1;
}

TrackChoice trackFor(const std::string &inputName)
{
	const uint32_t recorded = recordedTracks();
	const std::vector<AudioInput> inputs = audioInputs();
	TrackChoice choice;

	uint32_t candidates = recorded;
	if (!inputName.empty()) {
		candidates = 0;
		for (const AudioInput &input : inputs) {
			if (input.name == inputName)
				candidates = input.tracks & recorded;
		}
		if (!candidates)
			return choice;
	}

	// The recorded track it's on with the fewest other inputs (the first recorded track for "everything")
	int bestOthers = -1;
	for (int track = 1; track <= 6; track++) {
		const uint32_t bit = 1u << (track - 1);
		if (!(candidates & bit))
			continue;
		std::vector<std::string> others;
		for (const AudioInput &input : inputs) {
			if ((input.tracks & bit) && input.name != inputName)
				others.push_back(input.name);
		}
		if (inputName.empty() || bestOthers < 0 || (int)others.size() < bestOthers) {
			choice.track = track;
			choice.sharedWith = others;
			bestOthers = (int)others.size();
			if (inputName.empty() || bestOthers == 0)
				break;
		}
	}

	// In the file, audio streams are the recorded tracks in order
	choice.stream = choice.track > 0 ? countBits(recorded & ((1u << (choice.track - 1)) - 1)) : 0;

	return choice;
}

} // namespace capeesh
