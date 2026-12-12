/*
Capeesh Captions for OBS Studio
Copyright (C) 2026 Capeesh (https://capeesh.cc)

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.
*/

#pragma once

#include <functional>
#include <map>
#include <string>

#include "credentials.hpp"

namespace capeesh {

/* One answer from the Capeesh API */
struct ApiResponse {
	/* HTTP status (0: the request didn't get an answer, see error) */
	long status = 0;
	std::string body;
	/* Why there's no answer (no internet, bad address, …) */
	std::string error;
	/* Anything a caller attaches to pass along with the answer (e.g. a link that came with it) */
	std::string extra;

	bool ok() const { return status >= 200 && status < 300; }
	/* The server's "message" from a JSON error, else a readable description */
	std::string message() const;
};

/*
 * Calls to the Capeesh API (routes/api.php on the website), signed in with the API key and secret
 * (X-Capeesh-Key / X-Capeesh-Secret headers). Blocking: call these off the UI thread.
 */
class ApiClient {
public:
	ApiClient(std::string server, Credentials credentials);

	/* GET /api/v1/<path> */
	ApiResponse get(const std::string &path) const;
	/* POST /api/v1/<path> with a JSON body */
	ApiResponse postJson(const std::string &path, const std::string &json) const;

	/*
	 * POST /api/v1/<path>?<query> with a file as the raw body (streamed from disk). `progress` gets 0–1 as it
	 * uploads (from this thread).
	 */
	ApiResponse postFile(const std::string &path, const std::map<std::string, std::string> &query,
			     const std::string &file, const char *contentType,
			     const std::function<void(double)> &progress) const;

	/*
	 * GET /api/v1/<path> into a file (written as <file>.part, renamed when complete). `progress` gets 0–1.
	 * On an error the body (the server's JSON message) is in the response, and no file is left behind.
	 */
	ApiResponse download(const std::string &path, const std::string &file,
			     const std::function<void(double)> &progress) const;

	/* curl_global_init / cleanup: once, when the plugin loads / unloads */
	static void globalInit();
	static void globalCleanup();

private:
	std::string server_;
	Credentials credentials_;

	ApiResponse request(const std::string &method, const std::string &path, const std::string *body,
			    const char *contentType) const;
};

} // namespace capeesh
