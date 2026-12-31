<p align="center">
  <img src="./docs/banner.png" alt="Switch-NewPipe" width="848"/>
</p>

<p align="center">
  <strong>A free, open-source YouTube client for Nintendo Switch homebrew.</strong><br>
  Inspired by <a href="https://github.com/TeamNewPipe/NewPipe">NewPipe</a> &mdash; no Google account required, no ads, no tracking.
</p>

<p align="center">
  <a href="./README_kr.md">한국어</a>
</p>

---

## Screenshots

| Home Feed | Player (720p) |
|:-:|:-:|
| ![home](./docs/preview2.jpg) | ![player](./docs/preview1.jpg) |

## Install

1. Make sure your Switch has **Atmosphere CFW** with the Homebrew Menu
2. Download `switch_newpipe.nro` from the [latest release](../../releases/latest)
3. Copy it to `sdmc:/switch/switch_newpipe.nro`
4. Launch from the Homebrew Menu

## What You Can Do

- Choose Recommended, Search, Subscriptions, Subscription picks, Live, Music, Gaming, Library or Settings in the sidebar.
- Watch YouTube up to **1080p** in docked mode (**720p** handheld) — HLS streaming, no throttle
- Search for any video and play it immediately
- Scan a QR code to switch between YouTube accounts or import cookies for your subscriptions
- Save watch history and favorites locally
- English & Korean UI

## Controls

### Main UI

| Button | Action |
|--------|--------|
| `A` | Play video from list |
| `ZR` | Video actions, including Play next, Add to queue, favorites and channel |
| `ZL` | Open the play queue on the main screen to play, reorder or remove videos |
| `Y` | Open video details |
| `X` | Refresh / Reset defaults |
| `L / R` | Manage Google accounts / cookies in Subscriptions |

### Player

| Button | Action |
|--------|--------|
| `A` | Pause / Resume |
| `B` | Confirm exit, dismiss a menu or cancel the next video |
| `Up / Down` | Volume |
| `Left / Right` | Tap to seek 10 seconds or hold to preview and release to seek |
| `LB / RB` | Seek 60 seconds |
| `X` | Quality, playback speed and subtitles |
| `ZR` | Open chapters. Select with the D-pad, jump with A or close with B |
| `Y` | Pin or unpin playback information |

On progressive and UMP streams you can only seek inside the part that has already
been downloaded; the OSD progress bar shows that range and the reachable limit.

### Playback preferences and updates

- Disable feed autoplay in Settings to stop after one video. Videos you explicitly queue still play in order. The queue lasts until you exit the app.
- Volume leveling reduces loud videos using YouTube metadata when available. It never boosts quiet tracks.
- SponsorBlock is off by default. Enabling it sends a short hash prefix of each video ID to [SponsorBlock](https://sponsor.ajay.app/) to look up sponsor segments. Skips respect the available seek range.
- Under Settings, choose **Check for updates** and select stable releases or include betas. Confirm installation and restart the app when prompted. The updater requires the filename `switch_newpipe.nro` under `sdmc:/switch/` and retains a `.bak` copy. It checks HTTPS, the GitHub asset digest and SHA256SUMS.txt. Releases are not independently signed.

## Login (Optional)

### Google QR for subscribed channels

If your build shows an authentication service address on the QR screen, no
Google Cloud setup is required. That service processes device and token
requests. The Switch requests channel data directly from YouTube.
See [release configuration](oauth-server/README.md) for maintainers.

For a standalone build or a personal override, follow these steps.

Enable YouTube Data API v3 in Google Cloud, configure the consent screen and
add your account as a test user if required. Create a [TVs and Limited Input Devices OAuth client](https://developers.google.com/identity/protocols/oauth2/limited-input-device).
Save its downloaded JSON as `sdmc:/switch/switch_newpipe_google.json`.
The app reads `client_id` and `client_secret` at the root or under `installed`.

Open Subscriptions and press L. Scan the QR on a phone, enter the displayed
code and approve read-only access. Press L again to cancel. Select a channel
with A for recent videos. X returns to the first page. Google takes priority
on this tab while a TV account is active.

Select the header account or press L in Subscriptions to open TV accounts.
Choose Add account with QR to link another channel, select a saved name to
switch, or select Guest (YouTube if cookies are active) to keep the accounts
without using them. Remove current account deletes only the selected TV
session. The device stores channel IDs and names alongside credentials.
History, favorites and settings are shared across accounts.

The header shows your YouTube channel name and picture or Guest. With TV sign-in,
Recommended alternates between subscribed channels in relevance order.
Subscription picks sorts their recent uploads by date. Live shows active
broadcasts found in the same group. Press X in these three tabs to browse
the next six channels. The app checks six recent uploads per channel and
reuses results for two minutes, so some streams may be missing. These
recommendations are generated locally. Music and Gaming use public results.

The SD card stores a reusable credential in
`sdmc:/switch/switch_newpipe_google_session.json`. It is a plain refresh token
in standalone mode and an encrypted handle in service mode. Keep it private.
Remove access in your Google Account to revoke the grant.

### Cookie login for the video feed and personalized Home

**How to set up:**

1. Export your YouTube cookies from a browser (using a cookie export extension)
2. Save the file as `sdmc:/switch/switch_newpipe_auth.txt`
3. Restart the app

Supported formats: raw `Cookie` header, JSON `{"cookie_header":"..."}`, or Netscape `cookies.txt`.

Once logged in, your **Subscriptions** tab and **personalized Home recommendations** will be available.

## Playback Quality

Configure in **Settings** tab:

| Mode | Description |
|------|-------------|
| **Best** | Auto by console state: **1080p when docked**, **720p in handheld** |
| **1080p** | Always target 1080p (HLS), falls back gracefully |
| **720p** | Always target 720p (HLS), falls back gracefully |
| **320p** | Low quality (~360p progressive MP4) to save bandwidth |

## Data Files

All data is stored on your SD card:

| File | Purpose |
|------|---------|
| `sdmc:/switch/switch_newpipe.log` | Debug log |
| `sdmc:/switch/switch_newpipe_settings.json` | Settings |
| `sdmc:/switch/switch_newpipe_library.json` | Watch history & favorites |
| `sdmc:/switch/switch_newpipe_session.json` | Login session |
| `sdmc:/switch/switch_newpipe_auth.txt` | Cookie import (you provide this) |

## Build from Source

Requires Docker and a host C++ compiler.

```bash
# Full build (portlibs + app)
./build.sh

# App only (after first full build)
./build.sh --app-only

# Clean everything
./build.sh --clean
```

Output: `cmake-build-switch/switch_newpipe.nro`

<details>
<summary>Host validation tools (for development)</summary>

```bash
make host
./build/host/switch_newpipe_host
./build/host/switch_newpipe_host --search Zelda
./build/host/switch_newpipe_host --resolve 'https://www.youtube.com/watch?v=dQw4w9WgXcQ'
```

</details>

## Known Limitations

- Seek is not yet supported
- No in-app quality picker during playback
- No in-app Google OAuth (cookie import only)
- Channel pages are not fully browsable yet
- Comments and playlists load first page only

## Tech Stack

- **UI**: [Borealis](https://github.com/natinusala/borealis) (native Switch UI framework)
- **Playback**: mpv + FFmpeg (hardware-accelerated on Switch)
- **Networking**: libcurl + custom YouTube innertube API client
- **Build**: CMake, Docker, devkitPro toolchain

## License

This project is for educational purposes. It is not affiliated with YouTube, Google, or NewPipe.
