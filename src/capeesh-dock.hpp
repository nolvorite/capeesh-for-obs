/*
Capeesh Captions for OBS Studio
Copyright (C) 2026 Capeesh (https://capeesh.cc)

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.
*/

#pragma once

#include <QWidget>

class QAbstractButton;
#include <functional>
#include <string>
#include <vector>

#include "credentials.hpp"
#include "settings.hpp"

class QCheckBox;
class QComboBox;
class QGroupBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;

namespace capeesh {

struct ApiResponse;

/*
 * The "Capeesh Captions" dock in OBS (View → Docks). Sign-in with an API key, the captioning choices
 * (what starts it, language, audio track, what happens after upload, format), a preview of the caption
 * style an automatic export uses, and the recent recordings (filled in by the captioning steps).
 */
class CapeeshDock : public QWidget {
public:
	explicit CapeeshDock(QWidget *parent = nullptr);

	const Settings &settings() const { return settings_; }
	const Credentials &credentials() const { return credentials_; }

	/* Where a recording to caption came from */
	enum class Source { Recording, Replay, Picked };

	/*
	 * A finished recording to caption (from the recording / replay buffer events, or picked by hand). Waits
	 * until OBS has finished writing the file, then hands it on (Step 5: upload).
	 * Called on the UI thread.
	 */
	void captionRecording(const std::string &path, Source source);

	/* The recording / replay events (capeesh-plugin.cpp): only when the matching box is ticked */
	void onRecordingStopped();
	void onReplaySaved();

	/* Any slow work off the UI thread; it returns what to then run on the UI thread (if the dock still exists) */
	void runOnWorker(std::function<std::function<void()>()> work);

	/* Network work off the UI thread, its result back on it (if the dock still exists) */
	void runInBackground(std::function<ApiResponse()> work, std::function<void(const ApiResponse &)> done);

	/* Waits (up to `ms`) for requests still running, so the plugin isn't unloaded under them */
	static void waitForRequests(int ms);
	/* OBS is closing: long waits (for the words, for a render) stop, then waits as above */
	static void shutdown(int ms);

protected:
	/* Runs results posted from the request threads (see runInBackground) */
	bool event(QEvent *event) override;

private:
	Settings settings_;
	Credentials credentials_;
	bool connected_ = false;

	QLabel *status_ = nullptr;

	/* The on/off switch at the top of the panel (Settings::enabled) and the line under it */
	QAbstractButton *enabledSwitch_ = nullptr;
	QLabel *enabledNote_ = nullptr;

	QGroupBox *signInBox_ = nullptr;
	QLineEdit *keyEdit_ = nullptr;
	QLineEdit *secretEdit_ = nullptr;
	QPushButton *connectButton_ = nullptr;
	QLabel *signInError_ = nullptr;
	QLabel *getKeyLink_ = nullptr;

	QGroupBox *accountBox_ = nullptr;
	QLabel *accountLabel_ = nullptr;
	QLabel *tokenLabel_ = nullptr;
	QPushButton *buyTokensButton_ = nullptr;
	std::string purchaseUrl_;

	QCheckBox *onRecordingStop_ = nullptr;
	QCheckBox *onReplaySaved_ = nullptr;
	QCheckBox *openFolderWhenDone_ = nullptr;
	QComboBox *language_ = nullptr;
	QComboBox *audioInput_ = nullptr;
	QLabel *audioNote_ = nullptr;
	QComboBox *afterUpload_ = nullptr;
	QComboBox *format_ = nullptr;
	QLabel *formatLabel_ = nullptr;

	QGroupBox *styleBox_ = nullptr;
	QLabel *stylePreview_ = nullptr;
	QLabel *styleNote_ = nullptr;
	std::string styleChangeUrl_;

	QListWidget *recent_ = nullptr;
	QLabel *recentEmpty_ = nullptr;

	/* Recordings being captioned, newest last */
	struct Job {
		int id = 0;
		std::string path;
		Source source = Source::Recording;
		std::string status;
		bool failed = false;
		bool done = false;
		/* Which audio stream of the file to transcribe (from the Transcribe choice when it was added) */
		int stream = 0;
		/* The Capeesh draft, once uploaded */
		std::string draftHash;
		std::string editUrl;
		/* The caption video, once saved */
		std::string outputPath;
	};
	std::vector<Job> jobs_;
	int nextJobId_ = 1;
	std::string lastFolder_;

	Job *job(int id);
	void setJobStatus(int id, const std::string &status, bool failed = false, bool done = false);
	void refreshJobList();
	void pickRecording();
	/* Step 5: take the audio out of the recording and upload it as a draft */
	void uploadRecording(int id);
	void onUploaded(int id, const ApiResponse &response);
	/* Step 6: wait for the words, render with the default style, save it next to the recording */
	void makeCaptionVideo(int id);
	void showTokenBalance(long long balance);
	void captionLastRecording();

	QLabel *aboutLinks_ = nullptr;

#ifdef CAPEESH_SHOW_ADVANCED
	/* Test builds only: the Server field */
	QWidget *advanced_ = nullptr;
	QLineEdit *serverEdit_ = nullptr;
#endif

	void buildUi();
	/* The Audio Mixer inputs, refreshed whenever the list is opened (inputs come and go) */
	void refreshAudioInputs();
	void updateAudioNote();
	/* Links to the website (they follow Advanced → Server in test builds) */
	void updateLinks();
	void showConnected(bool connected);
	void updateFormatVisibility();
	void updateEnabledState();
	void saveSettings();

	/* Sign in with the typed (or saved) key: GET /api/v1/me */
	void connectAccount(const Credentials &credentials, bool fromSaved);
	void disconnectAccount();
	void applyMe(const std::string &json);
	void loadStylePreview();

	std::string server() const;
};

} // namespace capeesh
