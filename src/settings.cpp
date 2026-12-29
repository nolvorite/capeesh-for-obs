/*
Capeesh Captions for OBS Studio
Copyright (C) 2026 Capeesh (https://capeesh.cc)

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.
*/

#include "settings.hpp"

#include <obs-module.h>
#include <util/platform.h>

namespace capeesh {

namespace {

const char *FILE_NAME = "settings.json";

/* The config file's path (BMem: free with bfree) */
char *settingsPath()
{
	return obs_module_config_path(FILE_NAME);
}

std::string stringOr(obs_data_t *data, const char *name, const std::string &fallback)
{
	if (!obs_data_has_user_value(data, name))
		return fallback;
	const char *value = obs_data_get_string(data, name);

	return value && *value ? std::string(value) : fallback;
}

} // namespace

Settings Settings::load()
{
	Settings settings;
	char *path = settingsPath();
	obs_data_t *data = path ? obs_data_create_from_json_file_safe(path, "bak") : nullptr;
	bfree(path);
	if (!data)
		return settings;

	settings.server = stringOr(data, "server", settings.server);
	if (obs_data_has_user_value(data, "enabled"))
		settings.enabled = obs_data_get_bool(data, "enabled");
	if (obs_data_has_user_value(data, "onRecordingStop"))
		settings.onRecordingStop = obs_data_get_bool(data, "onRecordingStop");
	if (obs_data_has_user_value(data, "onReplaySaved"))
		settings.onReplaySaved = obs_data_get_bool(data, "onReplaySaved");
	if (obs_data_has_user_value(data, "openFolderWhenDone"))
		settings.openFolderWhenDone = obs_data_get_bool(data, "openFolderWhenDone");
	settings.afterUpload = stringOr(data, "afterUpload", settings.afterUpload);
	settings.format = stringOr(data, "format", settings.format);
	settings.language = stringOr(data, "language", settings.language);
	settings.audioInput = obs_data_has_user_value(data, "audioInput") ? obs_data_get_string(data, "audioInput")
									  : "";

	obs_data_release(data);

	return settings;
}

void Settings::save() const
{
	char *path = settingsPath();
	if (!path)
		return;

	// The plugin's config folder may not exist yet
	char *folder = obs_module_config_path("");
	if (folder) {
		os_mkdirs(folder);
		bfree(folder);
	}

	obs_data_t *data = obs_data_create();
	obs_data_set_string(data, "server", server.c_str());
	obs_data_set_bool(data, "enabled", enabled);
	obs_data_set_bool(data, "onRecordingStop", onRecordingStop);
	obs_data_set_bool(data, "onReplaySaved", onReplaySaved);
	obs_data_set_bool(data, "openFolderWhenDone", openFolderWhenDone);
	obs_data_set_string(data, "afterUpload", afterUpload.c_str());
	obs_data_set_string(data, "format", format.c_str());
	obs_data_set_string(data, "language", language.c_str());
	obs_data_set_string(data, "audioInput", audioInput.c_str());
	obs_data_save_json_safe(data, path, "tmp", "bak");
	obs_data_release(data);
	bfree(path);
}

std::string trimmedServer(const std::string &server)
{
	std::string trimmed = server;
	while (!trimmed.empty() && (trimmed.back() == '/' || trimmed.back() == ' '))
		trimmed.pop_back();
	while (!trimmed.empty() && trimmed.front() == ' ')
		trimmed.erase(trimmed.begin());

	return trimmed.empty() ? std::string(DEFAULT_SERVER) : trimmed;
}

} // namespace capeesh
