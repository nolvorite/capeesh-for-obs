/*
Capeesh Captions for OBS Studio
Copyright (C) 2026 Capeesh (https://capeesh.cc)

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.
*/

#include "capeesh-dock.hpp"

#include <QAbstractButton>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QEvent>
#include <QDesktopServices>
#include <QDir>
#include <QProcess>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QColor>
#include <QListWidget>
#include <QListWidgetItem>
#include <QPainter>
#include <QPixmap>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QThread>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <atomic>
#include <map>
#include <chrono>
#include <thread>

#include <obs-frontend-api.h>
#include <obs-module.h>
#include <plugin-support.h>
#include <util/platform.h>

#include "api-client.hpp"
#include "audio-inputs.hpp"
#include "caption-frame.hpp"
#include "recording-audio.hpp"

namespace capeesh {

namespace {

std::atomic<int> activeRequests{0};
/* OBS is closing: loops that wait on the server stop */
std::atomic<bool> shuttingDown{false};

/* Sleeps in small steps; false if OBS started closing meanwhile */
bool pause(int ms)
{
	for (int slept = 0; slept < ms; slept += 100) {
		if (shuttingDown)
			return false;
		std::this_thread::sleep_for(std::chrono::milliseconds(100));
	}

	return !shuttingDown;
}

/* A path that isn't taken yet: "name.captions.mp4", else "name.captions (2).mp4", … */
std::string freePath(const std::string &folder, const std::string &stem, const std::string &extension)
{
	std::string path = folder + "/" + stem + ".captions." + extension;
	for (int n = 2; os_file_exists(path.c_str()) && n < 1000; n++)
		path = folder + "/" + stem + ".captions (" + std::to_string(n) + ")." + extension;

	return path;
}

/*
 * A request's result, posted to the dock's (UI) thread. QCoreApplication::postEvent is used rather than
 * QMetaObject::invokeMethod with a lambda: that form needs Qt 6.7+, and OBS 31.0 ships Qt 6.6, where the
 * plugin would fail to load.
 */
const QEvent::Type ResultEventType = static_cast<QEvent::Type>(QEvent::registerEventType());

class ResultEvent : public QEvent {
public:
	explicit ResultEvent(std::function<void()> run) : QEvent(ResultEventType), run_(std::move(run)) {}
	void run() const { run_(); }

private:
	std::function<void()> run_;
};

QString q(const std::string &s)
{
	return QString::fromUtf8(s.c_str());
}

/*
 * Notes' text colour: the theme's own text colour, a little see-through. Works on OBS's dark and light themes
 * (palette(mid) was too dark on dark themes).
 */
QString mutedColor(const QWidget *widget)
{
	const QColor text = widget->palette().color(QPalette::WindowText);

	return QString("rgba(%1, %2, %3, 166)").arg(text.red()).arg(text.green()).arg(text.blue());
}

/* A link label that opens in the browser */
QLabel *linkLabel(QWidget *parent)
{
	auto *label = new QLabel(parent);
	label->setTextFormat(Qt::RichText);
	label->setTextInteractionFlags(Qt::TextBrowserInteraction);
	label->setOpenExternalLinks(true);

	return label;
}

QLabel *noteLabel(const QString &text, QWidget *parent)
{
	auto *label = new QLabel(text, parent);
	label->setWordWrap(true);
	label->setStyleSheet(QString("color: %1; font-size: 11px;").arg(mutedColor(label)));

	return label;
}

/*
 * An on/off switch (Qt has none): a checkable button drawn as a rounded track with a sliding knob, in the
 * theme's highlight colour when on. Click, or Space while focused, toggles it, like a checkbox.
 */
class ToggleSwitch : public QAbstractButton {
public:
	explicit ToggleSwitch(QWidget *parent = nullptr) : QAbstractButton(parent)
	{
		setCheckable(true);
		setCursor(Qt::PointingHandCursor);
		setFocusPolicy(Qt::StrongFocus);
	}

	QSize sizeHint() const override { return QSize(40, 22); }

protected:
	void paintEvent(QPaintEvent *) override
	{
		QPainter painter(this);
		painter.setRenderHint(QPainter::Antialiasing);

		const QRectF track = QRectF(rect()).adjusted(1, 1, -1, -1);
		const qreal radius = track.height() / 2;
		const QPalette &pal = palette();

		QColor trackColor = isChecked() ? pal.color(QPalette::Highlight) : pal.color(QPalette::Mid);
		if (!isEnabled())
			trackColor.setAlpha(110);
		painter.setPen(hasFocus() ? QPen(pal.color(QPalette::Highlight).lighter(140), 1.5) : Qt::NoPen);
		painter.setBrush(trackColor);
		painter.drawRoundedRect(track, radius, radius);

		const qreal knob = track.height() - 4;
		const qreal x = isChecked() ? track.right() - 2 - knob : track.left() + 2;
		painter.setPen(Qt::NoPen);
		painter.setBrush(isChecked() ? pal.color(QPalette::HighlightedText) : pal.color(QPalette::Light));
		painter.drawEllipse(QRectF(x, track.top() + 2, knob, knob));
	}
};

/* The caption video's size, for the style preview (square 1440 × 1440 with a vertical / second canvas) */
void canvasSize(int &width, int &height)
{
	captionFrameSize(width, height);
}

/*
 * Waits until OBS has finished writing a recording: the file exists and its size stays the same for two seconds
 * (up to two minutes). If OBS swapped the file for a remuxed copy (e.g. .mkv to .mp4), that copy is used.
 * Returns the file's path, or "" if it never settled.
 */
std::string waitForFinishedFile(std::string path)
{
	const std::string stem = path.substr(0, path.find_last_of('.'));
	int64_t lastSize = -1;
	int stableChecks = 0;

	for (int second = 0; second < 120; second++) {
		if (!os_file_exists(path.c_str())) {
			for (const char *ext : {".mp4", ".mov", ".mkv", ".flv", ".ts", ".m4v"}) {
				if (os_file_exists((stem + ext).c_str())) {
					path = stem + ext;
					break;
				}
			}
		}

		const int64_t size = os_file_exists(path.c_str()) ? os_get_file_size(path.c_str()) : -1;
		if (size > 0 && size == lastSize) {
			if (++stableChecks >= 2)
				return path;
		} else {
			stableChecks = 0;
		}
		lastSize = size;
		std::this_thread::sleep_for(std::chrono::seconds(1));
	}

	return lastSize > 0 ? path : std::string();
}

/* A list that refreshes itself just before it opens */
class InputComboBox : public QComboBox {
public:
	using QComboBox::QComboBox;
	std::function<void()> beforePopup;

	void showPopup() override
	{
		if (beforePopup)
			beforePopup();
		QComboBox::showPopup();
	}
};

/*
 * Opens the file's folder with the file selected: Explorer on Windows, Finder on macOS. On Linux, the file
 * manager is asked to show it (freedesktop FileManager1), else the folder just opens.
 */
void showInFolder(const std::string &path)
{
	const QString file = QDir::toNativeSeparators(QString::fromUtf8(path.c_str()));
#if defined(_WIN32)
	// Two arguments ("/select," then the path), so a path with spaces is quoted the way Explorer expects
	QProcess::startDetached("explorer.exe", {"/select,", file});
#elif defined(__APPLE__)
	QProcess::startDetached("open", {"-R", file});
#else
	const QString uri = QUrl::fromLocalFile(file).toString();
	if (!QProcess::startDetached("dbus-send",
				     {"--session", "--print-reply", "--dest=org.freedesktop.FileManager1",
				      "--type=method_call", "/org/freedesktop/FileManager1",
				      "org.freedesktop.FileManager1.ShowItems", "array:string:" + uri, "string:"}))
		QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(file).absolutePath()));
#endif
}

QString fileName(const std::string &path)
{
	return QFileInfo(QString::fromUtf8(path.c_str())).fileName();
}

} // namespace

CapeeshDock::CapeeshDock(QWidget *parent) : QWidget(parent)
{
	settings_ = Settings::load();
#ifndef CAPEESH_SHOW_ADVANCED
	// Release builds have no Server field: always the built-in website (a test address saved by a test build
	// on the same computer doesn't stick)
	settings_.server = DEFAULT_SERVER;
#endif
	credentials_ = Credentials::load();
	buildUi();
	showConnected(false);

	// Signed in before: check the saved key still works
	if (!credentials_.empty())
		connectAccount(credentials_, true);
}

std::string CapeeshDock::server() const
{
	return trimmedServer(settings_.server);
}

void CapeeshDock::runOnWorker(std::function<std::function<void()>()> work)
{
	QPointer<CapeeshDock> self(this);
	activeRequests++;
	std::thread([self, work = std::move(work)]() {
		std::function<void()> then = work();
		// Qt drops events for a receiver that's been deleted, so this is safe even if the dock is closing
		if (self && then)
			QCoreApplication::postEvent(self.data(), new ResultEvent(std::move(then)));
		activeRequests--;
	}).detach();
}

void CapeeshDock::runInBackground(std::function<ApiResponse()> work, std::function<void(const ApiResponse &)> done)
{
	runOnWorker([work = std::move(work), done = std::move(done)]() -> std::function<void()> {
		ApiResponse response = work();
		return [done, response]() {
			done(response);
		};
	});
}

bool CapeeshDock::event(QEvent *event)
{
	if (event->type() == ResultEventType) {
		static_cast<ResultEvent *>(event)->run();
		return true;
	}

	return QWidget::event(event);
}

void CapeeshDock::shutdown(int ms)
{
	shuttingDown = true;
	waitForRequests(ms);
}

void CapeeshDock::waitForRequests(int ms)
{
	for (int waited = 0; activeRequests > 0 && waited < ms; waited += 50)
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
}

void CapeeshDock::buildUi()
{
	auto *scroll = new QScrollArea(this);
	scroll->setWidgetResizable(true);
	scroll->setFrameShape(QFrame::NoFrame);
	auto *outer = new QVBoxLayout(this);
	outer->setContentsMargins(0, 0, 0, 0);
	outer->addWidget(scroll);

	auto *content = new QWidget(scroll);
	scroll->setWidget(content);
	auto *layout = new QVBoxLayout(content);
	layout->setSpacing(10);

	// ---- On / off switch ----
	// A title-less group box, so the OBS theme gives it the same background as the boxes below it (Sign In,
	// Captions...) on dark and light themes alike. Only the space kept for a title is taken away.
	auto *enableBox = new QGroupBox(content);
	enableBox->setObjectName("capeeshEnableBox");
	enableBox->setStyleSheet("#capeeshEnableBox { margin-top: 0px; padding-top: 0px; }");
	auto *enableRow = new QHBoxLayout(enableBox);
	enableRow->setContentsMargins(10, 8, 10, 8);
	auto *enableText = new QVBoxLayout();
	enableText->setSpacing(2);
	auto *enableTitle = new QLabel("Capeesh Captions", enableBox);
	enableTitle->setStyleSheet("font-weight: bold;");
	enableText->addWidget(enableTitle);
	enabledNote_ = noteLabel("", enableBox);
	enableText->addWidget(enabledNote_);
	enableRow->addLayout(enableText, 1);
	enabledSwitch_ = new ToggleSwitch(enableBox);
	enabledSwitch_->setChecked(settings_.enabled);
	enabledSwitch_->setAccessibleName("Capeesh Captions");
	enabledSwitch_->setToolTip("Turn automatic captioning on or off");
	enableRow->addWidget(enabledSwitch_, 0, Qt::AlignVCenter);
	enableTitle->setBuddy(enabledSwitch_);
	layout->addWidget(enableBox);

	status_ = new QLabel(content);
	status_->setWordWrap(true);
	status_->setStyleSheet("font-weight: bold;");
	layout->addWidget(status_);

	// ---- Sign in (not connected) ----
	signInBox_ = new QGroupBox("Sign In", content);
	auto *signIn = new QFormLayout(signInBox_);
	keyEdit_ = new QLineEdit(signInBox_);
	keyEdit_->setPlaceholderText("cpk_…");
	secretEdit_ = new QLineEdit(signInBox_);
	secretEdit_->setEchoMode(QLineEdit::Password);
	secretEdit_->setPlaceholderText("cps_…");
	signIn->addRow("API Key", keyEdit_);
	signIn->addRow("Secret", secretEdit_);
	connectButton_ = new QPushButton("Connect", signInBox_);
	signIn->addRow(connectButton_);
	signInError_ = noteLabel("", signInBox_);
	signInError_->setStyleSheet("color: #e5534b; font-size: 11px;");
	signInError_->hide();
	signIn->addRow(signInError_);
	getKeyLink_ = linkLabel(signInBox_);
	signIn->addRow(getKeyLink_);
	layout->addWidget(signInBox_);

	connect(connectButton_, &QPushButton::clicked, this, [this]() {
		Credentials typed;
		typed.key = keyEdit_->text().trimmed().toStdString();
		typed.secret = secretEdit_->text().trimmed().toStdString();
		if (typed.empty()) {
			signInError_->setText("Enter both the API key and its secret.");
			signInError_->show();
			return;
		}
		connectAccount(typed, false);
	});

	// ---- Account (connected) ----
	accountBox_ = new QGroupBox("Account", content);
	auto *account = new QVBoxLayout(accountBox_);
	accountLabel_ = new QLabel(accountBox_);
	accountLabel_->setWordWrap(true);
	account->addWidget(accountLabel_);
	tokenLabel_ = new QLabel(accountBox_);
	account->addWidget(tokenLabel_);
	buyTokensButton_ = new QPushButton("Buy Tokens", accountBox_);
	buyTokensButton_->hide();
	account->addWidget(buyTokensButton_);
	connect(buyTokensButton_, &QPushButton::clicked, this, [this]() {
		const std::string url = purchaseUrl_.empty() ? server() + "/tokens" : purchaseUrl_;
		QDesktopServices::openUrl(QUrl(q(url)));
	});
	auto *disconnectButton = new QPushButton("Disconnect", accountBox_);
	account->addWidget(disconnectButton);
	layout->addWidget(accountBox_);
	connect(disconnectButton, &QPushButton::clicked, this, [this]() { disconnectAccount(); });

	// ---- Captions ----
	auto *captionsBox = new QGroupBox("Captions", content);
	auto *captions = new QFormLayout(captionsBox);
	captions->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);

	openFolderWhenDone_ = new QCheckBox("Open Containing Folder When Done", captionsBox);
	openFolderWhenDone_->setChecked(settings_.openFolderWhenDone);
	captions->addRow(openFolderWhenDone_);
	onRecordingStop_ = new QCheckBox("Caption Each Recording When It Stops", captionsBox);
	onRecordingStop_->setChecked(settings_.onRecordingStop);
	captions->addRow(onRecordingStop_);
	onReplaySaved_ = new QCheckBox("Caption Saved Replay Buffer Clips", captionsBox);
	onReplaySaved_->setChecked(settings_.onReplaySaved);
	captions->addRow(onReplaySaved_);

	language_ = new QComboBox(captionsBox);
	// Filled from the website when signed in; until then, the saved choice
	language_->addItem(q(settings_.language), q(settings_.language));
	captions->addRow("Language", language_);

	auto *inputCombo = new InputComboBox(captionsBox);
	inputCombo->beforePopup = [this]() {
		refreshAudioInputs();
	};
	audioInput_ = inputCombo;
	captions->addRow("Transcribe", audioInput_);
	audioNote_ = noteLabel("", captionsBox);
	captions->addRow(audioNote_);
	refreshAudioInputs();

	afterUpload_ = new QComboBox(captionsBox);
	afterUpload_->addItem("Make The Caption Video Automatically OR", "render");
	afterUpload_->addItem("Open In The Capeesh Editor", "editor");
	afterUpload_->setCurrentIndex(settings_.afterUpload == "editor" ? 1 : 0);
	captions->addRow("Then", afterUpload_);

	format_ = new QComboBox(captionsBox);
	format_->addItem("Green-Screen MP4", "green_mp4");
	format_->addItem("Transparent MOV (ProRes 4444)", "transparent_mov");
	format_->addItem("Transparent WebM", "transparent_webm");
	const int formatIndex = format_->findData(q(settings_.format));
	format_->setCurrentIndex(formatIndex >= 0 ? formatIndex : 0);
	formatLabel_ = new QLabel("Format", captionsBox);
	captions->addRow(formatLabel_, format_);
	layout->addWidget(captionsBox);

	// ---- Caption style (automatic exports) ----
	styleBox_ = new QGroupBox("Caption Style", content);
	auto *style = new QVBoxLayout(styleBox_);
	stylePreview_ = new QLabel(styleBox_);
	stylePreview_->setAlignment(Qt::AlignCenter);
	stylePreview_->setMinimumHeight(80);
	stylePreview_->setText("Sign in to see your caption style.");
	style->addWidget(stylePreview_);
	styleNote_ = noteLabel("The caption video uses your default style from the Capeesh editor.", styleBox_);
	style->addWidget(styleNote_);
	auto *styleButtons = new QHBoxLayout();
	auto *refreshStyle = new QPushButton("Refresh", styleBox_);
	auto *changeStyle = new QPushButton("Change Style On Capeesh", styleBox_);
	styleButtons->addWidget(refreshStyle);
	styleButtons->addWidget(changeStyle);
	style->addLayout(styleButtons);
	layout->addWidget(styleBox_);
	connect(refreshStyle, &QPushButton::clicked, this, [this]() { loadStylePreview(); });
	// The Default Caption Style page, its preview in the shape of this OBS video
	connect(changeStyle, &QPushButton::clicked, this, [this]() {
		int width = 1920;
		int height = 1080;
		canvasSize(width, height);
		std::string url = styleChangeUrl_.empty() ? server() + "/make-caption/settings" : styleChangeUrl_;
		url += (url.find('?') == std::string::npos ? "?" : "&");
		url += "width=" + std::to_string(width) + "&height=" + std::to_string(height);
		QDesktopServices::openUrl(QUrl(q(url)));
	});

	// ---- Recent recordings (filled in by the captioning steps) ----
	auto *recentBox = new QGroupBox("Recent Recordings", content);
	auto *recentLayout = new QVBoxLayout(recentBox);
	recentEmpty_ = noteLabel("Nothing captioned yet.", recentBox);
	recentLayout->addWidget(recentEmpty_);
	recent_ = new QListWidget(recentBox);
	recent_->setWordWrap(true);
	recent_->setMinimumHeight(90);
	recent_->hide();
	recentLayout->addWidget(recent_);
	auto *recentButtons = new QHBoxLayout();
	auto *captionLast = new QPushButton("Caption Last Recording", recentBox);
	auto *pickFile = new QPushButton("Caption A File…", recentBox);
	recentButtons->addWidget(captionLast);
	recentButtons->addWidget(pickFile);
	recentLayout->addLayout(recentButtons);
	layout->addWidget(recentBox);
	connect(captionLast, &QPushButton::clicked, this, [this]() { captionLastRecording(); });
	connect(pickFile, &QPushButton::clicked, this, [this]() { pickRecording(); });
	// Double-click: show the recording's folder
	connect(recent_, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *item) {
		const Job *found = job(item->data(Qt::UserRole).toInt());
		if (found)
			QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(q(found->path)).absolutePath()));
	});

	// ---- About Capeesh ----
	auto *aboutBox = new QGroupBox("About Capeesh", content);
	auto *about = new QVBoxLayout(aboutBox);
	auto *aboutText =
		new QLabel("Upload a video and Capeesh writes, times and styles the captions for you. Highlight "
			   "each spoken word, add emojis, and export for Reels, TikTok, Shorts or YouTube.",
			   aboutBox);
	aboutText->setWordWrap(true);
	about->addWidget(aboutText);
	aboutLinks_ = linkLabel(aboutBox);
	about->addWidget(aboutLinks_);
	layout->addWidget(aboutBox);

	// ---- Advanced: the website address (to test against a local copy). Only in test builds
	// (CMake CAPEESH_SHOW_ADVANCED, on in CMakeUserPresets.json); release builds always use DEFAULT_SERVER ----
#ifdef CAPEESH_SHOW_ADVANCED
	auto *advancedToggle = new QPushButton("Show Advanced", content);
	advancedToggle->setFlat(true);
	layout->addWidget(advancedToggle, 0, Qt::AlignLeft);
	advanced_ = new QWidget(content);
	auto *advanced = new QFormLayout(advanced_);
	advanced->setContentsMargins(0, 0, 0, 0);
	serverEdit_ = new QLineEdit(q(settings_.server), advanced_);
	advanced->addRow("Server", serverEdit_);
	advanced_->hide();
	layout->addWidget(advanced_);
	connect(advancedToggle, &QPushButton::clicked, this, [this, advancedToggle]() {
		advanced_->setVisible(!advanced_->isVisible());
		advancedToggle->setText(advanced_->isVisible() ? "Hide Advanced" : "Show Advanced");
	});
	connect(serverEdit_, &QLineEdit::editingFinished, this, [this]() {
		const std::string value = trimmedServer(serverEdit_->text().toStdString());
		if (value == settings_.server)
			return;
		settings_.server = value;
		serverEdit_->setText(q(value));
		saveSettings();
		updateLinks();
		if (!credentials_.empty())
			connectAccount(credentials_, true);
	});
#endif

	layout->addStretch(1);

	updateLinks();

	// Saving every change
	connect(enabledSwitch_, &QAbstractButton::toggled, this, [this](bool on) {
		settings_.enabled = on;
		saveSettings();
		updateEnabledState();
	});
	connect(onRecordingStop_, &QCheckBox::toggled, this, [this](bool on) {
		settings_.onRecordingStop = on;
		saveSettings();
		updateEnabledState();
	});
	connect(openFolderWhenDone_, &QCheckBox::toggled, this, [this](bool on) {
		settings_.openFolderWhenDone = on;
		saveSettings();
	});
	connect(onReplaySaved_, &QCheckBox::toggled, this, [this](bool on) {
		settings_.onReplaySaved = on;
		saveSettings();
		updateEnabledState();
	});
	connect(language_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) {
		const QString value = language_->currentData().toString();
		if (!value.isEmpty()) {
			settings_.language = value.toStdString();
			saveSettings();
		}
	});
	connect(audioInput_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) {
		settings_.audioInput = audioInput_->currentData().toString().toStdString();
		saveSettings();
		updateAudioNote();
	});
	connect(afterUpload_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) {
		settings_.afterUpload = afterUpload_->currentData().toString().toStdString();
		saveSettings();
		updateFormatVisibility();
	});
	connect(format_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) {
		settings_.format = format_->currentData().toString().toStdString();
		saveSettings();
	});

	updateFormatVisibility();
	updateEnabledState();
}

/*
 * The switch's line ("On: …" / "Off: …"). Off greys out the two automatic-captioning choices (their values are
 * kept); everything else stays usable, so a recording can still be captioned by hand.
 */
void CapeeshDock::updateEnabledState()
{
	const bool on = settings_.enabled;
	onRecordingStop_->setEnabled(on);
	onReplaySaved_->setEnabled(on);

	if (!on) {
		enabledNote_->setText(
			"Off: recordings aren't captioned automatically. You can still caption one below.");
	} else if (settings_.onRecordingStop && settings_.onReplaySaved) {
		enabledNote_->setText("On: recordings and saved replay clips are captioned automatically.");
	} else if (settings_.onRecordingStop) {
		enabledNote_->setText("On: each recording is captioned when it stops.");
	} else if (settings_.onReplaySaved) {
		enabledNote_->setText("On: saved replay clips are captioned automatically.");
	} else {
		enabledNote_->setText("On, but nothing is set to be captioned automatically. Choose what below.");
	}
}

void CapeeshDock::updateLinks()
{
	const QString base = q(server());
	getKeyLink_->setText(QString("<a href=\"%1/api-keys\">Get An API Key</a>").arg(base));
	aboutLinks_->setText(
		QString("<a href=\"%1\">Visit Capeesh</a> · <a href=\"%1/privacy-policy\">Privacy Policy</a>")
			.arg(base));
}

void CapeeshDock::updateFormatVisibility()
{
	// The format and the style preview only matter when the plugin makes the caption video itself
	const bool render = settings_.afterUpload != "editor";
	format_->setVisible(render);
	formatLabel_->setVisible(render);
	styleBox_->setVisible(render);
}

void CapeeshDock::saveSettings()
{
	settings_.save();
}

void CapeeshDock::showConnected(bool connected)
{
	connected_ = connected;
	signInBox_->setVisible(!connected);
	accountBox_->setVisible(connected);
	if (!connected) {
		status_->setText("Not connected. Sign in with an API key from your Capeesh account.");
		stylePreview_->setPixmap(QPixmap());
		stylePreview_->setText("Sign in to see your caption style.");
	}
}

void CapeeshDock::connectAccount(const Credentials &credentials, bool fromSaved)
{
	connectButton_->setEnabled(false);
	connectButton_->setText("Connecting…");
	signInError_->hide();
	status_->setText("Connecting to Capeesh…");

	const std::string base = server();
	runInBackground([base, credentials]() { return ApiClient(base, credentials).get("me"); },
			[this, credentials, fromSaved](const ApiResponse &response) {
				connectButton_->setEnabled(true);
				connectButton_->setText("Connect");

				if (!response.ok()) {
					// A saved key that no longer works: back to the sign-in form, with why
					if (fromSaved)
						keyEdit_->setText(q(credentials.key));
					signInError_->setText(q(response.message()));
					signInError_->show();
					showConnected(false);
					if (response.status == 0)
						status_->setText("Couldn't reach Capeesh.");
					return;
				}

				credentials_ = credentials;
				if (!fromSaved) {
					if (!credentials_.save())
						obs_log(LOG_WARNING, "Couldn't save the API key in %s",
							Credentials::storeName());
					secretEdit_->clear();
				}
				applyMe(response.body);
				showConnected(true);
				loadStylePreview();
			});
}

void CapeeshDock::disconnectAccount()
{
	Credentials::clear();
	credentials_ = Credentials();
	keyEdit_->clear();
	secretEdit_->clear();
	showConnected(false);
}

void CapeeshDock::applyMe(const std::string &json)
{
	obs_data_t *me = obs_data_create_from_json(json.c_str());
	if (!me)
		return;

	const QString name = q(obs_data_get_string(me, "name"));
	const QString email = q(obs_data_get_string(me, "email"));
	obs_data_t *tokens = obs_data_get_obj(me, "tokens");
	const long long balance = tokens ? obs_data_get_int(tokens, "balance") : 0;
	obs_data_release(tokens);

	status_->setText("Connected to Capeesh");
	tokenLabel_->setText(QString("Token Count: %1").arg(balance));
	accountLabel_->setText(
		QString("Signed in as <b>%1</b><br>%2").arg(name.toHtmlEscaped(), email.toHtmlEscaped()));

	// Out of tokens: the Buy Tokens button (the website's Purchase Tokens page)
	purchaseUrl_ = obs_data_get_string(me, "purchaseUrl");
	buyTokensButton_->setVisible(balance < 1);

	// Languages from the website (config/transcription.php), keeping the current choice
	obs_data_array_t *languages = obs_data_get_array(me, "languages");
	if (languages && obs_data_array_count(languages) > 0) {
		const QString current = q(settings_.language);
		language_->blockSignals(true);
		language_->clear();
		for (size_t i = 0; i < obs_data_array_count(languages); i++) {
			obs_data_t *item = obs_data_array_item(languages, i);
			language_->addItem(q(obs_data_get_string(item, "label")),
					   q(obs_data_get_string(item, "value")));
			obs_data_release(item);
		}
		const int index = language_->findData(current);
		language_->setCurrentIndex(index >= 0 ? index : 0);
		language_->blockSignals(false);
		if (index < 0) {
			settings_.language = language_->currentData().toString().toStdString();
			saveSettings();
		}
	}
	obs_data_array_release(languages);
	obs_data_release(me);
}

void CapeeshDock::loadStylePreview()
{
	if (credentials_.empty())
		return;

	int width = 1920;
	int height = 1080;
	canvasSize(width, height);
	stylePreview_->setText("Loading your caption style…");

	const std::string base = server();
	const Credentials credentials = credentials_;
	runInBackground(
		[base, credentials, width, height]() {
			ApiClient client(base, credentials);
			// The change link comes with the style; the picture is a separate call
			ApiResponse style = client.get("caption-style");
			ApiResponse preview = client.get("caption-style/preview?width=" + std::to_string(width) +
							 "&height=" + std::to_string(height));
			if (style.ok() && preview.ok()) {
				// Both in one response for the UI thread: the change link, then the PNG
				obs_data_t *data = obs_data_create_from_json(style.body.c_str());
				std::string change = data ? obs_data_get_string(data, "changeUrl") : "";
				if (data)
					obs_data_release(data);
				preview.extra = change;
			}
			return preview;
		},
		[this](const ApiResponse &response) {
			if (!response.ok()) {
				stylePreview_->setText(
					QString("Couldn't load the style: %1").arg(q(response.message())));
				return;
			}
			styleChangeUrl_ = response.extra;
			QPixmap picture;
			picture.loadFromData(reinterpret_cast<const uchar *>(response.body.data()),
					     (uint)response.body.size(), "PNG");
			if (picture.isNull()) {
				stylePreview_->setText("Couldn't show the style preview.");
				return;
			}
			const int maxWidth = std::max(160, stylePreview_->width());
			stylePreview_->setPixmap(
				picture.scaledToWidth(std::min(maxWidth, picture.width()), Qt::SmoothTransformation));
		});
}

// ---------- Recordings to caption (Step 4: finding them; Step 5 uploads them) ----------

void CapeeshDock::onRecordingStopped()
{
	if (!settings_.enabled || !settings_.onRecordingStop)
		return;
	char *path = obs_frontend_get_last_recording();
	if (path && *path)
		captionRecording(path, Source::Recording);
	bfree(path);
}

void CapeeshDock::onReplaySaved()
{
	if (!settings_.enabled || !settings_.onReplaySaved)
		return;
	char *path = obs_frontend_get_last_replay();
	if (path && *path)
		captionRecording(path, Source::Replay);
	bfree(path);
}

void CapeeshDock::captionLastRecording()
{
	char *path = obs_frontend_get_last_recording();
	const std::string last = path ? path : "";
	bfree(path);
	if (last.empty()) {
		recentEmpty_->setText("OBS hasn't made a recording since it opened. Use Caption A File… instead.");
		return;
	}
	captionRecording(last, Source::Recording);
}

void CapeeshDock::pickRecording()
{
	QString folder = q(lastFolder_);
	if (folder.isEmpty()) {
		char *output = obs_frontend_get_current_record_output_path();
		folder = output ? q(output) : QString();
		bfree(output);
	}

	const QString picked = QFileDialog::getOpenFileName(
		this, "Caption A Recording", folder,
		"Videos and audio (*.mp4 *.mkv *.mov *.flv *.ts *.m4v *.webm *.mp3 *.wav *.m4a);;All files (*)");
	if (picked.isEmpty())
		return;
	captionRecording(picked.toStdString(), Source::Picked);
}

void CapeeshDock::captionRecording(const std::string &path, Source source)
{
	lastFolder_ = QFileInfo(q(path)).absolutePath().toStdString();

	Job added;
	added.id = nextJobId_++;
	added.path = path;
	added.source = source;
	added.status = "Waiting for OBS to finish the file…";
	// The track the Transcribe choice is on now (the file holds the recorded tracks, in order)
	added.stream = trackFor(settings_.audioInput).stream;
	jobs_.push_back(added);
	// Only the last 20 are listed
	if (jobs_.size() > 20)
		jobs_.erase(jobs_.begin());
	refreshJobList();
	obs_log(LOG_INFO, "Recording to caption: %s", path.c_str());

	const int id = added.id;
	if (credentials_.empty() || !connected_) {
		setJobStatus(id, "Sign in to Capeesh above, then use Caption Last Recording.", true, true);
		return;
	}

	runOnWorker([this, id, path]() -> std::function<void()> {
		const std::string finished = waitForFinishedFile(path);
		return [this, id, finished]() {
			if (finished.empty()) {
				setJobStatus(id, "The file couldn't be read (was it moved or deleted?).", true, true);
				return;
			}
			if (Job *found = job(id))
				found->path = finished;
			uploadRecording(id);
		};
	});
}

void CapeeshDock::uploadRecording(int id)
{
	Job *found = job(id);
	if (!found)
		return;

	// Everything the upload needs, read here on the UI thread
	const std::string recording = found->path;
	const int stream = found->stream;
	const std::string title = QFileInfo(q(recording)).completeBaseName().toStdString();
	const std::string language = settings_.language;
	const bool square = hasExtraCanvas();
	int frameWidth = 1920;
	int frameHeight = 1080;
	captionFrameSize(frameWidth, frameHeight);
	std::string obsFps;
	obs_video_info ovi = {};
	if (obs_get_video_info(&ovi) && ovi.fps_num > 0 && ovi.fps_den > 0)
		obsFps = std::to_string(ovi.fps_num) + "/" + std::to_string(ovi.fps_den);

	char *folder = obs_module_config_path("uploads");
	const std::string uploads = folder ? folder : "";
	bfree(folder);
	if (!uploads.empty())
		os_mkdirs(uploads.c_str());
	const std::string audioFile = uploads + "/recording-" + std::to_string(os_gettime_ns()) + ".mka";

	const std::string base = server();
	const Credentials credentials = credentials_;
	QPointer<CapeeshDock> self(this);
	setJobStatus(id, "Taking out the audio…");

	runOnWorker([=]() -> std::function<void()> {
		// Status from this thread: posted to the dock
		auto post = [self](std::function<void()> run) {
			if (self)
				QCoreApplication::postEvent(self.data(), new ResultEvent(std::move(run)));
		};

		const RecordingAudio audio = extractAudio(recording, stream, audioFile);
		if (!audio.ok) {
			os_unlink(audioFile.c_str());
			const std::string error = audio.error;
			return [this, id, error]() {
				setJobStatus(id, error, true, true);
			};
		}

		// The caption video's size: square with a vertical / second canvas, else the recording's own size
		const int width = square ? frameWidth : (audio.width > 0 ? audio.width : frameWidth);
		const int height = square ? frameHeight : (audio.height > 0 ? audio.height : frameHeight);
		const std::string fps = !audio.fps.empty() ? audio.fps : obsFps;

		std::map<std::string, std::string> query = {
			{"title", title},
			{"width", std::to_string(width)},
			{"height", std::to_string(height)},
			{"language", language},
			{"client", "obs"},
		};
		if (!fps.empty())
			query["fps"] = fps;

		post([this, id]() { setJobStatus(id, "Uploading the audio… 0%"); });
		int lastPercent = 0;
		const std::function<void(double)> progress = [&lastPercent, post, this, id](double done) {
			const int percent = (int)(done * 100);
			if (percent >= lastPercent + 5) {
				lastPercent = percent;
				post([this, id, percent]() {
					setJobStatus(id, "Uploading the audio… " + std::to_string(percent) + "%");
				});
			}
		};
		ApiResponse response =
			ApiClient(base, credentials).postFile("drafts", query, audioFile, "audio/x-matroska", progress);
		os_unlink(audioFile.c_str());

		return [this, id, response]() {
			onUploaded(id, response);
		};
	});
}

void CapeeshDock::onUploaded(int id, const ApiResponse &response)
{
	if (!response.ok()) {
		if (response.status == 402)
			buyTokensButton_->show();
		setJobStatus(id, response.message(), true, true);
		return;
	}

	obs_data_t *data = obs_data_create_from_json(response.body.c_str());
	obs_data_t *draft = data ? obs_data_get_obj(data, "draft") : nullptr;
	Job *found = job(id);
	if (found && draft) {
		found->draftHash = obs_data_get_string(draft, "hash");
		found->editUrl = obs_data_get_string(draft, "editUrl");
	}
	obs_data_release(draft);
	obs_data_release(data);
	if (!found)
		return;

	// "Open In The Capeesh Editor": straight there (the words are found while it opens)
	if (settings_.afterUpload == "editor" && !found->editUrl.empty()) {
		QDesktopServices::openUrl(QUrl(q(found->editUrl)));
		setJobStatus(id, "Uploaded and opened in the Capeesh editor.", false, true);
		return;
	}
	makeCaptionVideo(id);
}

void CapeeshDock::showTokenBalance(long long balance)
{
	tokenLabel_->setText(QString("Token Count: %1").arg(balance));
	buyTokensButton_->setVisible(balance < 1);
}

void CapeeshDock::makeCaptionVideo(int id)
{
	Job *found = job(id);
	if (!found || found->draftHash.empty()) {
		setJobStatus(id, "Uploaded, but Capeesh didn't say which draft it made.", true, true);
		return;
	}

	const std::string hash = found->draftHash;
	const QFileInfo recording(q(found->path));
	const std::string folder = recording.absolutePath().toStdString();
	const std::string stem = recording.completeBaseName().toStdString();
	// The Format choice: green screen MP4, or transparent MOV / WebM
	const std::string format = settings_.format;
	const std::string type = format == "green_mp4" ? "green_screen" : "transparent";
	const std::string extension = format == "transparent_webm"  ? "webm"
				      : format == "transparent_mov" ? "mov"
								    : "mp4";
	const std::string body = type == "transparent" ? "{\"type\":\"transparent\",\"format\":\"" + extension + "\"}"
						       : std::string("{\"type\":\"green_screen\"}");
	const std::string base = server();
	const Credentials credentials = credentials_;
	QPointer<CapeeshDock> self(this);
	setJobStatus(id, "Finding the words…");

	runOnWorker([=]() -> std::function<void()> {
		auto post = [self](std::function<void()> run) {
			if (self)
				QCoreApplication::postEvent(self.data(), new ResultEvent(std::move(run)));
		};
		auto status = [post, this, id](const std::string &text) {
			post([this, id, text]() { setJobStatus(id, text); });
		};
		auto fail = [this, id](const std::string &text) -> std::function<void()> {
			return [this, id, text]() {
				setJobStatus(id, text, true, true);
			};
		};
		const ApiClient api(base, credentials);

		// 1. The words (the audio is prepared first, then transcribed)
		for (int waited = 0;; waited += 3) {
			const ApiResponse response = api.get("drafts/" + hash);
			if (response.ok()) {
				obs_data_t *data = obs_data_create_from_json(response.body.c_str());
				obs_data_t *draft = data ? obs_data_get_obj(data, "draft") : nullptr;
				const std::string state = draft ? obs_data_get_string(draft, "status") : "";
				const std::string words = draft ? obs_data_get_string(draft, "transcriptStatus") : "";
				const std::string error = draft ? obs_data_get_string(draft, "error") : "";
				const bool canRender = draft && obs_data_get_bool(draft, "canRender");
				obs_data_release(draft);
				obs_data_release(data);

				if (canRender)
					break;
				if (state == "failed" || words == "failed")
					return fail(error.empty() ? "Capeesh couldn't find the words in this recording."
								  : error);
				if (words == "skipped")
					return fail("This recording has no sound to transcribe.");
				status(state == "ready" ? "Finding the words…" : "Preparing the audio…");
			} else if (response.status == 401 || response.status == 404) {
				return fail(response.message());
			}
			// Otherwise (no internet for a moment): keep trying
			if (waited > 45 * 60)
				return fail(
					"Finding the words took too long. Open the draft on Capeesh to check on it.");
			if (!pause(3000))
				return {};
		}

		// 2. The caption video, with the default style (Api\DraftsController::render)
		status("Starting the caption video…");
		const ApiResponse started = api.postJson("drafts/" + hash + "/render", body);
		std::string renderId;
		if (started.ok()) {
			obs_data_t *data = obs_data_create_from_json(started.body.c_str());
			obs_data_t *render = data ? obs_data_get_obj(data, "render") : nullptr;
			obs_data_t *tokens = data ? obs_data_get_obj(data, "tokens") : nullptr;
			if (render)
				renderId = obs_data_get_string(render, "id");
			if (tokens) {
				const long long balance = obs_data_get_int(tokens, "balance");
				post([this, balance]() { showTokenBalance(balance); });
			}
			obs_data_release(tokens);
			obs_data_release(render);
			obs_data_release(data);
		} else if (started.status == 402) {
			const std::string message = started.message();
			return [this, id, message]() {
				buyTokensButton_->show();
				setJobStatus(id, message, true, true);
			};
		} else if (started.status == 409) {
			// Already being made (e.g. a second try): follow that one
			const ApiResponse draft = api.get("drafts/" + hash);
			obs_data_t *data = obs_data_create_from_json(draft.body.c_str());
			obs_data_t *info = data ? obs_data_get_obj(data, "draft") : nullptr;
			obs_data_array_t *renders = info ? obs_data_get_array(info, "renders") : nullptr;
			for (size_t i = 0; renders && i < obs_data_array_count(renders) && renderId.empty(); i++) {
				obs_data_t *render = obs_data_array_item(renders, i);
				if (std::string(obs_data_get_string(render, "type")) == type)
					renderId = obs_data_get_string(render, "id");
				obs_data_release(render);
			}
			obs_data_array_release(renders);
			obs_data_release(info);
			obs_data_release(data);
		}
		if (renderId.empty())
			return fail(started.ok() ? "Capeesh didn't start the caption video." : started.message());

		// 3. Wait for it
		for (int waited = 0;; waited += 2) {
			const ApiResponse response = api.get("renders/" + renderId);
			if (response.ok()) {
				obs_data_t *data = obs_data_create_from_json(response.body.c_str());
				obs_data_t *render = data ? obs_data_get_obj(data, "render") : nullptr;
				const std::string state = render ? obs_data_get_string(render, "status") : "";
				const std::string error = render ? obs_data_get_string(render, "error") : "";
				const long long percent = render ? obs_data_get_int(render, "progress") : 0;
				obs_data_release(render);
				obs_data_release(data);

				if (state == "ready")
					break;
				if (state == "failed")
					return fail(error.empty() ? "The caption video couldn't be made." : error);
				status(state == "rendering"
					       ? "Making the caption video… " + std::to_string(percent) + "%"
					       : "Waiting for its turn to be made…");
			} else if (response.status == 401 || response.status == 404) {
				return fail(response.message());
			}
			if (waited > 2 * 60 * 60)
				return fail("The caption video took too long. Download it from the draft on Capeesh.");
			if (!pause(2000))
				return {};
		}

		// 4. Save it next to the recording
		const std::string output = freePath(folder, stem, extension);
		status("Saving the caption video…");
		int lastPercent = 0;
		const std::function<void(double)> progress = [&lastPercent, status](double done) {
			const int percent = (int)(done * 100);
			if (percent >= lastPercent + 10) {
				lastPercent = percent;
				status("Saving the caption video… " + std::to_string(percent) + "%");
			}
		};
		const ApiResponse saved = api.download("renders/" + renderId + "/download", output, progress);
		if (!saved.ok())
			return fail(saved.message());

		return [this, id, output]() {
			if (Job *done = job(id))
				done->outputPath = output;
			setJobStatus(id, "Done: saved as " + fileName(output).toStdString(), false, true);
			if (settings_.openFolderWhenDone)
				showInFolder(output);
		};
	});
}

CapeeshDock::Job *CapeeshDock::job(int id)
{
	for (Job &j : jobs_) {
		if (j.id == id)
			return &j;
	}

	return nullptr;
}

void CapeeshDock::setJobStatus(int id, const std::string &status, bool failed, bool done)
{
	Job *found = job(id);
	if (!found)
		return;
	found->status = status;
	found->failed = failed;
	found->done = done;
	refreshJobList();
}

void CapeeshDock::refreshJobList()
{
	recent_->clear();
	for (auto it = jobs_.rbegin(); it != jobs_.rend(); ++it) {
		const char *from = it->source == Source::Replay   ? "Replay"
				   : it->source == Source::Picked ? "File"
								  : "Recording";
		auto *item = new QListWidgetItem(QString("%1 · %2\n%3").arg(from, fileName(it->path), q(it->status)),
						 recent_);
		item->setData(Qt::UserRole, it->id);
		item->setToolTip(q(it->path) + "\n(double-click to open its folder)");
		if (it->failed)
			item->setForeground(QColor(229, 83, 75));
	}
	recent_->setVisible(!jobs_.empty());
	recentEmpty_->setVisible(jobs_.empty());
	if (jobs_.empty())
		recentEmpty_->setText("Nothing captioned yet.");
}

// ---------- What to transcribe: an Audio Mixer input ----------

void CapeeshDock::refreshAudioInputs()
{
	const QString current = q(settings_.audioInput);
	audioInput_->blockSignals(true);
	audioInput_->clear();
	audioInput_->addItem("Everything In The Recording", QString());
	for (const AudioInput &input : audioInputs())
		audioInput_->addItem(q(input.name), q(input.name));

	int index = audioInput_->findData(current);
	if (index < 0 && !current.isEmpty()) {
		// Chosen before but not in this scene collection: kept, marked missing
		audioInput_->addItem(current + " (not found)", current);
		index = audioInput_->count() - 1;
	}
	audioInput_->setCurrentIndex(index >= 0 ? index : 0);
	audioInput_->blockSignals(false);
	updateAudioNote();
}

void CapeeshDock::updateAudioNote()
{
	const std::string input = settings_.audioInput;
	const TrackChoice choice = trackFor(input);

	QString note;
	QString color = mutedColor(audioNote_);
	if (choice.track == 0) {
		note = "This input isn't on a track your recordings include. Tick one of its tracks in Edit → Advanced Audio "
		       "Properties, and that track in Settings → Output → Recording.";
		color = "#e5534b";
	} else if (input.empty()) {
		note = QString("Transcribes the recording's audio (Track %1).").arg(choice.track);
	} else if (choice.sharedWith.empty()) {
		note = QString("Transcribes Track %1, which only has this input.").arg(choice.track);
	} else {
		QStringList others;
		for (const std::string &name : choice.sharedWith)
			others << q(name);
		note = QString("Track %1 also has %2, so that will be transcribed too. For captions of this input only, give "
			       "it a track of its own (Edit → Advanced Audio Properties) and record that track (Settings → "
			       "Output → Recording).")
			       .arg(choice.track)
			       .arg(others.join(", "));
		color = "#d08a2e";
	}
	audioNote_->setText(note);
	audioNote_->setStyleSheet(QString("color: %1; font-size: 11px;").arg(color));
}

} // namespace capeesh
