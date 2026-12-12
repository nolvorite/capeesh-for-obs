/*
Capeesh Captions for OBS Studio
Copyright (C) 2026 Capeesh (https://capeesh.cc)

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.
*/

#include <QPointer>

#include <obs-frontend-api.h>
#include <obs-module.h>
#include <plugin-support.h>

#include "api-client.hpp"
#include "capeesh-dock.hpp"

/*
 * Called by plugin-main.c (the module's entry points): sets up the web client, adds the
 * "Capeesh Captions" dock (Docks menu) and listens for finished recordings / saved replay clips.
 */
namespace {

/* The dock (OBS owns it once added; QPointer turns null if OBS deletes it) */
QPointer<capeesh::CapeeshDock> dock;

/* Finished recordings and saved replay clips go to the dock (which checks its "Caption …" boxes) */
void onFrontendEvent(enum obs_frontend_event event, void *)
{
	if (!dock)
		return;
	if (event == OBS_FRONTEND_EVENT_RECORDING_STOPPED)
		dock->onRecordingStopped();
	else if (event == OBS_FRONTEND_EVENT_REPLAY_BUFFER_SAVED)
		dock->onReplaySaved();
}

} // namespace

extern "C" bool capeesh_load(void)
{
	capeesh::ApiClient::globalInit();

	auto *created = new capeesh::CapeeshDock();
	if (obs_frontend_add_dock_by_id("capeesh-captions", "Capeesh Captions", created)) {
		dock = created;
		obs_frontend_add_event_callback(onFrontendEvent, nullptr);
	} else {
		obs_log(LOG_WARNING, "Couldn't add the Capeesh Captions dock");
		delete created;
	}

	return true;
}

extern "C" void capeesh_unload(void)
{
	obs_frontend_remove_event_callback(onFrontendEvent, nullptr);
	// Let requests still running finish (the dock itself belongs to OBS by now)
	capeesh::CapeeshDock::shutdown(3000);
	capeesh::ApiClient::globalCleanup();
}
