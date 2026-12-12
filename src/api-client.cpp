/*
Capeesh Captions for OBS Studio
Copyright (C) 2026 Capeesh (https://capeesh.cc)

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.
*/

#include "api-client.hpp"

#include <curl/curl.h>
#include <obs-module.h>
#include <plugin-support.h>
#include <util/platform.h>

#include <cstdio>

#include "settings.hpp"

namespace capeesh {

namespace {

size_t collect(char *data, size_t size, size_t count, void *user)
{
	static_cast<std::string *>(user)->append(data, size * count);

	return size * count;
}

std::string userAgent()
{
	return std::string("CapeeshOBS/") + PLUGIN_VERSION;
}

size_t readFile(char *buffer, size_t size, size_t count, void *user)
{
	return fread(buffer, size, count, static_cast<FILE *>(user));
}

struct DownloadTarget {
	FILE *file = nullptr;
	std::string errorBody;
	long status = 0;
	CURL *curl = nullptr;
};

/* Writes the body to the file when the answer is a success, else keeps it (the error message) */
size_t writeDownload(char *data, size_t size, size_t count, void *user)
{
	auto *target = static_cast<DownloadTarget *>(user);
	if (target->status == 0)
		curl_easy_getinfo(target->curl, CURLINFO_RESPONSE_CODE, &target->status);
	if (target->status >= 200 && target->status < 300)
		return fwrite(data, size, count, target->file) * size;

	target->errorBody.append(data, size * count);
	return size * count;
}

int downloadProgress(void *user, curl_off_t total, curl_off_t received, curl_off_t, curl_off_t)
{
	const auto *progress = static_cast<const std::function<void(double)> *>(user);
	if (progress && *progress && total > 0)
		(*progress)((double)received / (double)total);

	return 0;
}

int uploadProgress(void *user, curl_off_t, curl_off_t, curl_off_t total, curl_off_t sent)
{
	const auto *progress = static_cast<const std::function<void(double)> *>(user);
	if (progress && *progress && total > 0)
		(*progress)((double)sent / (double)total);

	return 0;
}

} // namespace

std::string ApiResponse::message() const
{
	if (status == 0)
		return error.empty() ? "Couldn't reach Capeesh. Check your internet connection." : error;

	obs_data_t *data = obs_data_create_from_json(body.c_str());
	std::string text;
	if (data) {
		const char *m = obs_data_get_string(data, "message");
		if (m && *m)
			text = m;
		obs_data_release(data);
	}
	if (!text.empty())
		return text;
	if (status == 401)
		return "Invalid API key or secret.";
	if (status == 429)
		return "Too many requests. Wait a minute and try again.";

	return "Capeesh answered with an error (HTTP " + std::to_string(status) + ").";
}

ApiClient::ApiClient(std::string server, Credentials credentials)
	: server_(trimmedServer(server)),
	  credentials_(std::move(credentials))
{
}

void ApiClient::globalInit()
{
	curl_global_init(CURL_GLOBAL_DEFAULT);
}

void ApiClient::globalCleanup()
{
	curl_global_cleanup();
}

ApiResponse ApiClient::get(const std::string &path) const
{
	return request("GET", path, nullptr, nullptr);
}

ApiResponse ApiClient::postJson(const std::string &path, const std::string &json) const
{
	return request("POST", path, &json, "application/json");
}

ApiResponse ApiClient::postFile(const std::string &path, const std::map<std::string, std::string> &query,
				const std::string &file, const char *contentType,
				const std::function<void(double)> &progress) const
{
	ApiResponse response;
	FILE *body = os_fopen(file.c_str(), "rb");
	if (!body) {
		response.error = "Couldn't open the audio to upload.";
		return response;
	}
	const int64_t size = os_get_file_size(file.c_str());

	CURL *curl = curl_easy_init();
	if (!curl) {
		fclose(body);
		response.error = "Couldn't start a web request.";
		return response;
	}

	std::string url = server_ + "/api/v1/" + path;
	char separator = '?';
	for (const auto &[name, value] : query) {
		char *escaped = curl_easy_escape(curl, value.c_str(), (int)value.size());
		url += separator + name + "=" + (escaped ? escaped : "");
		curl_free(escaped);
		separator = '&';
	}

	char curlError[CURL_ERROR_SIZE] = {0};
	struct curl_slist *headers = nullptr;
	headers = curl_slist_append(headers, "Accept: application/json");
	headers = curl_slist_append(headers, ("X-Capeesh-Key: " + credentials_.key).c_str());
	headers = curl_slist_append(headers, ("X-Capeesh-Secret: " + credentials_.secret).c_str());
	headers = curl_slist_append(headers, (std::string("Content-Type: ") + contentType).c_str());
	// Don't wait for a "100 Continue" before sending
	headers = curl_slist_append(headers, "Expect:");

	curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
	curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
	curl_easy_setopt(curl, CURLOPT_USERAGENT, userAgent().c_str());
	curl_easy_setopt(curl, CURLOPT_POST, 1L);
	curl_easy_setopt(curl, CURLOPT_READFUNCTION, readFile);
	curl_easy_setopt(curl, CURLOPT_READDATA, body);
	curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t)size);
	curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, uploadProgress);
	curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &progress);
	curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
	curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
	// No time limit for big files, but give up if nothing moves for a minute
	curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1L);
	curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 60L);
	curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, curlError);
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, collect);
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response.body);
	curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);

	const CURLcode code = curl_easy_perform(curl);
	if (code == CURLE_OK) {
		curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &response.status);
	} else {
		response.error = curlError[0] ? curlError : curl_easy_strerror(code);
		obs_log(LOG_WARNING, "Upload to %s failed: %s", url.c_str(), response.error.c_str());
	}

	curl_slist_free_all(headers);
	curl_easy_cleanup(curl);
	fclose(body);

	return response;
}

ApiResponse ApiClient::download(const std::string &path, const std::string &file,
				const std::function<void(double)> &progress) const
{
	ApiResponse response;
	const std::string part = file + ".part";
	DownloadTarget target;
	target.file = os_fopen(part.c_str(), "wb");
	if (!target.file) {
		response.error = "Couldn't create the file next to the recording (is the folder read-only?).";
		return response;
	}

	CURL *curl = curl_easy_init();
	if (!curl) {
		fclose(target.file);
		os_unlink(part.c_str());
		response.error = "Couldn't start a web request.";
		return response;
	}
	target.curl = curl;

	const std::string url = server_ + "/api/v1/" + path;
	char curlError[CURL_ERROR_SIZE] = {0};
	struct curl_slist *headers = nullptr;
	headers = curl_slist_append(headers, "Accept: application/json");
	headers = curl_slist_append(headers, ("X-Capeesh-Key: " + credentials_.key).c_str());
	headers = curl_slist_append(headers, ("X-Capeesh-Secret: " + credentials_.secret).c_str());

	curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
	curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
	curl_easy_setopt(curl, CURLOPT_USERAGENT, userAgent().c_str());
	curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
	curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
	curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1L);
	curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 60L);
	curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, curlError);
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeDownload);
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, &target);
	curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, downloadProgress);
	curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &progress);
	curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
	curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);

	const CURLcode code = curl_easy_perform(curl);
	fclose(target.file);
	if (code == CURLE_OK) {
		curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &response.status);
	} else {
		response.error = curlError[0] ? curlError : curl_easy_strerror(code);
		obs_log(LOG_WARNING, "Download of %s failed: %s", url.c_str(), response.error.c_str());
	}
	curl_slist_free_all(headers);
	curl_easy_cleanup(curl);

	if (response.ok()) {
		os_unlink(file.c_str());
		if (os_rename(part.c_str(), file.c_str()) != 0) {
			os_unlink(part.c_str());
			response.status = 0;
			response.error = "Couldn't save the caption video next to the recording.";
		}
	} else {
		response.body = target.errorBody;
		os_unlink(part.c_str());
	}

	return response;
}

ApiResponse ApiClient::request(const std::string &method, const std::string &path, const std::string *body,
			       const char *contentType) const
{
	ApiResponse response;
	CURL *curl = curl_easy_init();
	if (!curl) {
		response.error = "Couldn't start a web request.";
		return response;
	}

	const std::string url = server_ + "/api/v1/" + path;
	char curlError[CURL_ERROR_SIZE] = {0};

	struct curl_slist *headers = nullptr;
	headers = curl_slist_append(headers, "Accept: application/json");
	headers = curl_slist_append(headers, ("X-Capeesh-Key: " + credentials_.key).c_str());
	headers = curl_slist_append(headers, ("X-Capeesh-Secret: " + credentials_.secret).c_str());
	if (contentType)
		headers = curl_slist_append(headers, (std::string("Content-Type: ") + contentType).c_str());

	curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
	curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
	curl_easy_setopt(curl, CURLOPT_USERAGENT, userAgent().c_str());
	curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
	curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
	curl_easy_setopt(curl, CURLOPT_TIMEOUT, 60L);
	curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, curlError);
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, collect);
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response.body);
	curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);

	if (method == "POST") {
		curl_easy_setopt(curl, CURLOPT_POST, 1L);
		curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body ? body->c_str() : "");
		curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, body ? (long)body->size() : 0L);
	}

	const CURLcode code = curl_easy_perform(curl);
	if (code == CURLE_OK) {
		curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &response.status);
	} else {
		response.error = curlError[0] ? curlError : curl_easy_strerror(code);
		obs_log(LOG_WARNING, "%s %s failed: %s", method.c_str(), url.c_str(), response.error.c_str());
	}

	curl_slist_free_all(headers);
	curl_easy_cleanup(curl);

	return response;
}

} // namespace capeesh
