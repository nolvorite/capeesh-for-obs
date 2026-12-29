# Capeesh Captions for OBS Studio

Caption your OBS recordings automatically with [Capeesh](https://capeesh.cc). Stop a recording (or save a
replay clip) and the plugin sends its audio to Capeesh, finds the words, and saves a caption video right next to
your recording: a green-screen MP4, or a transparent MOV / WebM to lay over your footage in any editor.

## Download

**[⬇ Download for Windows](https://github.com/nolvorite/capeesh-for-obs/releases/latest/download/capeesh-captions-windows-x64-setup.exe)** · [Other systems and versions](https://github.com/nolvorite/capeesh-for-obs/releases/latest)

On the release page, under **Assets**, pick the file for your computer:

| System | File ending in | How to install |
|---|---|---|
| Windows 10 / 11 (64-bit) | `capeesh-captions-windows-x64-setup.exe` | Close OBS, run the installer |
| Windows (manual) | `windows-x64.zip` | Close OBS, unzip into `C:\ProgramData\obs-studio\plugins` |
| macOS 12+ (Apple Silicon and Intel) | `macos-universal.pkg` | Close OBS, open the .pkg |
| Ubuntu 24.04 | `.deb` | `sudo apt install ./<file>.deb` |

Needs **OBS Studio 31.0 or newer**. Older versions: [all releases](https://github.com/nolvorite/capeesh-for-obs/releases).

New to Capeesh? [Sign up with the OBS code](https://capeesh.cc/register?code=OBS) to start with **3 free tokens**
instead of 1.

## Getting started

1. Install the plugin and open OBS.
2. Open the panel: **Docks → Capeesh Captions**.
3. Make an API key on your [Capeesh API Keys page](https://capeesh.cc/api-keys), paste the key and secret into
   the panel and press **Connect**. They're kept in your system's password store (Windows Credential Manager,
   macOS Keychain, or the Linux Secret Service).
4. Choose:
   - **Language** spoken in your recordings (or *Multiple Languages* if you switch between them)
   - **Transcribe**: everything in the recording, or one Audio Mixer input such as your microphone
   - **Then**: make the caption video automatically, or open the draft in the Capeesh editor to fine-tune it
   - **Format**: green-screen MP4, transparent MOV (ProRes 4444) or transparent WebM
5. Record. When you stop, the caption video appears next to the recording as `YourRecording.captions.mp4`, and
   its folder opens with the file selected.

**Turning it off:** the **Capeesh Captions** switch at the top of the panel turns automatic captioning off and on.
While it's off, recordings and replay clips are left alone (nothing is uploaded or charged), and you stay signed in.
**Caption Last Recording** and **Caption A File…** still work, so you can caption one recording by hand.

The caption style is your default style on Capeesh. **Change Style On Capeesh** opens the Default Caption Style
page with a preview in the shape of your OBS video.

### Tips

- **Caption only your voice:** put your microphone on its own audio track (Edit → Advanced Audio Properties) and
  record that track (Settings → Output → Recording → Audio Track). Then pick your microphone under *Transcribe*.
- **Vertical setups:** with Aitum Vertical or a second canvas, caption videos are made square (1440 × 1440) so one
  file suits both your horizontal and vertical recordings.
- Each recording is one Capeesh draft and uses tokens like any upload. Recordings up to 60 minutes.

## Building from source

The plugin is built with CMake from the [OBS plugin template](https://github.com/obsproject/obs-plugintemplate).
The first configure downloads OBS's sources and libraries into `.deps` (about 3 GB).

**Windows** (Visual Studio 2022 with "Desktop development with C++", CMake 3.28+):

```
cmake --preset windows-x64
cmake --build --preset windows-x64
cmake --install build_x64 --config RelWithDebInfo --prefix "C:\ProgramData\obs-studio\plugins"
```

With Visual Studio 2026, add a `CMakeUserPresets.json` preset that inherits `windows-x64` with the generator
`Visual Studio 18 2026` (CMake 4.2+). `CAPEESH_DEFAULT_SERVER` sets the website the plugin talks to (default
`https://capeesh.cc`), and `CAPEESH_SHOW_ADVANCED=ON` adds a Server field to the panel for testing against another
copy of the website (off by default, so releases always use the default).

**Windows installer:** build with the release settings (in this repo's own setup: the
`windows-x64-vs2026-release` preset, which builds into `build_release_x64`), stage the files, then package them with [Inno Setup 6](https://jrsoftware.org/isinfo.php):

```
cmake --install build_release_x64 --config RelWithDebInfo --prefix release\RelWithDebInfo
"C:\Program Files (x86)\Inno Setup 6\ISCC.exe" installer\capeesh-captions.iss
```

This makes `release\capeesh-captions-windows-x64-setup.exe`. Attach it to each release under that exact name:
the README's direct download link always points to the newest release's copy.

**macOS / Linux:** `cmake --preset macos` / `cmake --preset ubuntu-x86_64`, then build with the same preset. On
Ubuntu, install `libcurl4-openssl-dev`, `libsecret-1-dev`, `libavformat-dev`, `libavcodec-dev` and
`libavutil-dev` first.

**Releases:** pushing a version tag (e.g. `0.1.0`) makes GitHub build every system and create a draft release
with the files attached. Add the Windows installer to it, then publish.

## Privacy

The plugin sends Capeesh the audio of the recordings you caption (one audio track, never the video) and your
API key. See the [Capeesh Privacy Policy](https://capeesh.cc/privacy-policy).

## License

GPL-2.0 (like OBS Studio). See [LICENSE](LICENSE).
