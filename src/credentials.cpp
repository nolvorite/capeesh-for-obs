/*
Capeesh Captions for OBS Studio
Copyright (C) 2026 Capeesh (https://capeesh.cc)

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.
*/

#include "credentials.hpp"

#include <obs-module.h>
#include <util/platform.h>

#if defined(_WIN32)
#include <windows.h>
#include <wincred.h>
#elif defined(__APPLE__)
#include <Security/Security.h>
#elif defined(CAPEESH_HAVE_LIBSECRET)
#include <libsecret/secret.h>
#endif

namespace capeesh {

namespace {

/* Stored as one value: "key\nsecret" */
[[maybe_unused]] std::string join(const Credentials &c)
{
	return c.key + "\n" + c.secret;
}

[[maybe_unused]] Credentials split(const std::string &value)
{
	Credentials c;
	const size_t newline = value.find('\n');
	if (newline != std::string::npos) {
		c.key = value.substr(0, newline);
		c.secret = value.substr(newline + 1);
	}

	return c;
}

} // namespace

#if defined(_WIN32)

namespace {
const wchar_t *TARGET = L"Capeesh Captions (OBS)";
}

Credentials Credentials::load()
{
	PCREDENTIALW cred = nullptr;
	if (!CredReadW(TARGET, CRED_TYPE_GENERIC, 0, &cred))
		return {};

	std::string value(reinterpret_cast<const char *>(cred->CredentialBlob), cred->CredentialBlobSize);
	CredFree(cred);

	return split(value);
}

bool Credentials::save() const
{
	const std::string value = join(*this);
	CREDENTIALW cred = {};
	cred.Type = CRED_TYPE_GENERIC;
	cred.TargetName = const_cast<wchar_t *>(TARGET);
	cred.CredentialBlobSize = (DWORD)value.size();
	cred.CredentialBlob = reinterpret_cast<LPBYTE>(const_cast<char *>(value.data()));
	cred.Persist = CRED_PERSIST_LOCAL_MACHINE;
	cred.UserName = const_cast<wchar_t *>(L"Capeesh API key");

	return CredWriteW(&cred, 0) == TRUE;
}

void Credentials::clear()
{
	CredDeleteW(TARGET, CRED_TYPE_GENERIC, 0);
}

const char *Credentials::storeName()
{
	return "Windows Credential Manager";
}

bool Credentials::isPlainFile()
{
	return false;
}

#elif defined(__APPLE__)

namespace {
const char *SERVICE = "cc.capeesh.obs-captions";
const char *ACCOUNT = "api-key";

CFMutableDictionaryRef baseQuery()
{
	CFMutableDictionaryRef query = CFDictionaryCreateMutable(nullptr, 0, &kCFTypeDictionaryKeyCallBacks,
								 &kCFTypeDictionaryValueCallBacks);
	CFStringRef service = CFStringCreateWithCString(nullptr, SERVICE, kCFStringEncodingUTF8);
	CFStringRef account = CFStringCreateWithCString(nullptr, ACCOUNT, kCFStringEncodingUTF8);
	CFDictionarySetValue(query, kSecClass, kSecClassGenericPassword);
	CFDictionarySetValue(query, kSecAttrService, service);
	CFDictionarySetValue(query, kSecAttrAccount, account);
	CFRelease(service);
	CFRelease(account);

	return query;
}
} // namespace

Credentials Credentials::load()
{
	CFMutableDictionaryRef query = baseQuery();
	CFDictionarySetValue(query, kSecReturnData, kCFBooleanTrue);
	CFDictionarySetValue(query, kSecMatchLimit, kSecMatchLimitOne);

	CFTypeRef result = nullptr;
	const OSStatus status = SecItemCopyMatching(query, &result);
	CFRelease(query);
	if (status != errSecSuccess || !result)
		return {};

	CFDataRef data = (CFDataRef)result;
	std::string value(reinterpret_cast<const char *>(CFDataGetBytePtr(data)), (size_t)CFDataGetLength(data));
	CFRelease(result);

	return split(value);
}

bool Credentials::save() const
{
	const std::string value = join(*this);
	CFDataRef data = CFDataCreate(nullptr, reinterpret_cast<const UInt8 *>(value.data()), (CFIndex)value.size());

	CFMutableDictionaryRef query = baseQuery();
	CFMutableDictionaryRef update = CFDictionaryCreateMutable(nullptr, 0, &kCFTypeDictionaryKeyCallBacks,
								  &kCFTypeDictionaryValueCallBacks);
	CFDictionarySetValue(update, kSecValueData, data);
	OSStatus status = SecItemUpdate(query, update);
	CFRelease(update);

	if (status == errSecItemNotFound) {
		CFDictionarySetValue(query, kSecValueData, data);
		status = SecItemAdd(query, nullptr);
	}
	CFRelease(query);
	CFRelease(data);

	return status == errSecSuccess;
}

void Credentials::clear()
{
	CFMutableDictionaryRef query = baseQuery();
	SecItemDelete(query);
	CFRelease(query);
}

const char *Credentials::storeName()
{
	return "macOS Keychain";
}

bool Credentials::isPlainFile()
{
	return false;
}

#elif defined(CAPEESH_HAVE_LIBSECRET)

namespace {
const SecretSchema *schema()
{
	static const SecretSchema s = []() {
		SecretSchema schema = {};
		schema.name = "cc.capeesh.obs-captions";
		schema.flags = SECRET_SCHEMA_NONE;
		schema.attributes[0].name = "app";
		schema.attributes[0].type = SECRET_SCHEMA_ATTRIBUTE_STRING;
		return schema;
	}();
	return &s;
}
} // namespace

Credentials Credentials::load()
{
	GError *error = nullptr;
	gchar *value = secret_password_lookup_sync(schema(), nullptr, &error, "app", "capeesh-obs", nullptr);
	if (error) {
		g_error_free(error);
		return {};
	}
	if (!value)
		return {};

	Credentials c = split(value);
	secret_password_free(value);

	return c;
}

bool Credentials::save() const
{
	GError *error = nullptr;
	const gboolean ok = secret_password_store_sync(schema(), SECRET_COLLECTION_DEFAULT, "Capeesh Captions (OBS)",
						       join(*this).c_str(), nullptr, &error, "app", "capeesh-obs",
						       nullptr);
	if (error) {
		g_error_free(error);
		return false;
	}

	return ok;
}

void Credentials::clear()
{
	secret_password_clear_sync(schema(), nullptr, nullptr, "app", "capeesh-obs", nullptr);
}

const char *Credentials::storeName()
{
	return "the desktop's password store";
}

bool Credentials::isPlainFile()
{
	return false;
}

#else

/* No password store (Linux without libsecret): a file in the plugin's config folder */

Credentials Credentials::load()
{
	char *path = obs_module_config_path("credentials.json");
	obs_data_t *data = path ? obs_data_create_from_json_file(path) : nullptr;
	bfree(path);
	if (!data)
		return {};

	Credentials c;
	c.key = obs_data_get_string(data, "key");
	c.secret = obs_data_get_string(data, "secret");
	obs_data_release(data);

	return c;
}

bool Credentials::save() const
{
	char *folder = obs_module_config_path("");
	if (folder) {
		os_mkdirs(folder);
		bfree(folder);
	}
	char *path = obs_module_config_path("credentials.json");
	if (!path)
		return false;

	obs_data_t *data = obs_data_create();
	obs_data_set_string(data, "key", key.c_str());
	obs_data_set_string(data, "secret", secret.c_str());
	const bool ok = obs_data_save_json(data, path);
	obs_data_release(data);
	bfree(path);

	return ok;
}

void Credentials::clear()
{
	char *path = obs_module_config_path("credentials.json");
	if (path) {
		os_unlink(path);
		bfree(path);
	}
}

const char *Credentials::storeName()
{
	return "a file in OBS's settings folder";
}

bool Credentials::isPlainFile()
{
	return true;
}

#endif

} // namespace capeesh
