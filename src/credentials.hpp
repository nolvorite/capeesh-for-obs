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
 * The Capeesh API key and secret, kept in the computer's own password store:
 *  - Windows: Credential Manager ("Capeesh Captions (OBS)" under Windows Credentials)
 *  - macOS:   Keychain (service "cc.capeesh.obs-captions")
 *  - Linux:   the desktop's Secret Service (GNOME Keyring / KWallet) through libsecret; without it,
 *             a file in the plugin's config folder (plain text: the panel says so)
 */
struct Credentials {
	std::string key;
	std::string secret;

	bool empty() const { return key.empty() || secret.empty(); }

	static Credentials load();
	/* false if the password store refused it */
	bool save() const;
	static void clear();

	/* Where they're kept, for the panel ("Windows Credential Manager", …) */
	static const char *storeName();
	/* true when they're in a plain file (Linux without a password store) */
	static bool isPlainFile();
};

} // namespace capeesh
