<h1 align="center">
  <img src="images/logo.png" alt="logo" height="40"> ESP32-P4 NINA Display
</h1>

<p align="center">
  <a href="https://github.com/chvvkumar/ESP32-P4-NINA-Display/actions/workflows/build.yml?query=branch%3Amain"><img src="https://img.shields.io/github/actions/workflow/status/chvvkumar/ESP32-P4-NINA-Display/build.yml?branch=main&label=build%20(main)&logo=github" alt="Build (main)"></a>
  <a href="https://github.com/chvvkumar/ESP32-P4-NINA-Display/actions/workflows/build.yml?query=branch%3Adev"><img src="https://img.shields.io/github/actions/workflow/status/chvvkumar/ESP32-P4-NINA-Display/build.yml?branch=dev&label=build%20(dev)&logo=github" alt="Build (dev)"></a>
  <a href="https://github.com/chvvkumar/ESP32-P4-NINA-Display/releases/latest"><img src="https://img.shields.io/github/v/release/chvvkumar/ESP32-P4-NINA-Display?label=version&logo=semver&logoColor=white" alt="Version"></a>
  <a href="https://github.com/espressif/esp-idf/tree/v5.5.7"><img src="https://img.shields.io/badge/ESP--IDF-v5.5.7-blue?logo=espressif" alt="ESP-IDF"></a>
  <a href="https://lvgl.io/"><img src="https://img.shields.io/badge/LVGL-v9.5.0-red?logo=data:image/svg+xml;base64,PHN2ZyB4bWxucz0iaHR0cDovL3d3dy53My5vcmcvMjAwMC9zdmciIHZpZXdCb3g9IjAgMCAyNCAyNCI+PHBhdGggZmlsbD0iI2ZmZiIgZD0iTTEyIDJDNi40OCAyIDIgNi40OCAyIDEyczQuNDggMTAgMTAgMTAgMTAtNC40OCAxMC0xMFMxNy41MiAyIDEyIDJ6bTAgMThjLTQuNDEgMC04LTMuNTktOC04czMuNTktOCA4LTggOCAzLjU5IDggOC0zLjU5IDgtOCA4eiIvPjwvc3ZnPg==" alt="LVGL"></a>
</p>

<p align="center">
  <img src="https://img.shields.io/badge/dynamic/json?url=https://raw.githubusercontent.com/chvvkumar/ESP32-P4-NINA-Display/badges/firmware-metrics.json&query=$.flash_size&label=Flash&logo=memory&color=orange" alt="Flash Size">
  <img src="https://img.shields.io/badge/dynamic/json?url=https://raw.githubusercontent.com/chvvkumar/ESP32-P4-NINA-Display/badges/firmware-metrics.json&query=$.psram&label=PSRAM&logo=memory&color=purple" alt="PSRAM">
  <img src="https://img.shields.io/badge/dynamic/json?url=https://raw.githubusercontent.com/chvvkumar/ESP32-P4-NINA-Display/badges/firmware-metrics.json&query=$.factory_size&label=Factory%20Binary&logo=chip&color=green" alt="Factory Size">
  <img src="https://img.shields.io/badge/dynamic/json?url=https://raw.githubusercontent.com/chvvkumar/ESP32-P4-NINA-Display/badges/firmware-metrics.json&query=$.ota_size&label=OTA%20Binary&logo=chip&color=green" alt="OTA Size">
</p>

A touchscreen dashboard for [N.I.N.A. astrophotography software](https://nighttime-imaging.eu/), built for the Waveshare ESP32-P4 touch panels: the square 4B, the round 3.4C and 4C, and the 7" 7B. It reads the [ninaAPI Advanced plugin](https://github.com/christian-photo/ninaAPI) and shows live session data for up to three NINA instances.

It also shows other pages: a clock with weather, 3D moon, Spotify, AllSky panel, GOES, solar and custom images, weather radar, cloud cover, JSON and Home Assistant tiles, OctoPrint and ADS-B. The onboard speaker announces alerts and session events.

<p align="center">
  <img src="images/boards_hero.jpg" alt="Round, square and landscape panels running side by side" width="900">
</p>

<table align="center">
  <tr>
    <td align="center"><img src="images/pic1.jpg" alt="Display showing a NINA instance page" width="420"></td>
    <td align="center"><img src="images/imagepreview.jpg" alt="Display showing the full-screen image preview" width="420"></td>
  </tr>
</table>

## Table of Contents

- [Hardware](#hardware)
- [Installation](#installation)
- [First-Time Setup](#first-time-setup)
- [Security](#security)
- [Telemetry](#telemetry)
- [Pages](#pages)
- [Navigation and Home Page](#navigation-and-home-page)
- [Themes](#themes)
- [Notifications and Voice Alerts](#notifications-and-voice-alerts)
- [Web UI](#web-ui)
- [Web API](#web-api)
- [Power and Display](#power-and-display)
- [Diagnostics](#diagnostics)
- [Building from Source](#building-from-source)
- [Troubleshooting](#troubleshooting)
- [Acknowledgements](#acknowledgements)

## Hardware

Four Waveshare ESP32-P4 touch panels are supported. All four run the same features; the pages adapt to the panel shape and size. The 4B, 3.4C and 4C are tested. The 7B is the newest: it runs on the author's board, and not every page has been checked on it yet.

| Board | Panel | First flash over USB | Later updates |
|-------|-------|----------------------|---------------|
| [ESP32-P4-WIFI6-Touch-LCD-4B](https://www.waveshare.com/esp32-p4-wifi6-touch-lcd-4b.htm?sku=31416) | Square, 720x720 | `nina-display-factory.bin` | `nina-display-ota.bin` |
| [ESP32-P4-WIFI6-Touch-LCD-3.4C](https://www.waveshare.com/esp32-p4-wifi6-touch-lcd-3.4c.htm?sku=31523) | Round, 3.4 inch, 800x800 | `nina-display-round-factory.bin` | `nina-display-round-ota.bin` |
| [ESP32-P4-WIFI6-Touch-LCD-4C](https://www.waveshare.com/esp32-p4-wifi6-touch-lcd-3.4c.htm?sku=31522) | Round, 4 inch, 720x720 | `nina-display-round-factory.bin` | `nina-display-round-ota.bin` |
| [ESP32-P4-WIFI6-Touch-LCD-7B](https://docs.waveshare.com/ESP32-P4-WIFI6-Touch-LCD-7B) | Landscape, 7 inch, 1024x600 | `nina-display-landscape-factory.bin` | `nina-display-landscape-ota.bin` |

Notes for the 7B:

- Never flash a square or round file on the 7B. Those builds drive GPIO 26 and 27 as backlight and display reset, and the 7B wires those pins to RS485.
- It uses ESP32-P4 chip revision 3.x, so the landscape files do not start on the other three boards.
- Command-line esptool must be version 5.3 or newer. The web flasher works as is.
- The screen is landscape only. It can be turned upside down, not to portrait.

Notes for the round boards: Both boards use the same firmware file. The firmware defaults to the 3.4C panel. On the 4C, set Panel Size once on Device > Display > Hardware, then restart. The setting survives a factory reset.

The device refuses an over-the-air upload of the wrong firmware family and explains the mismatch on screen. A wrong image flashed over USB leaves the screen dark but keeps the web interface reachable, so you can upload the correct file.

Printable stands: [4B stand](https://www.thingiverse.com/thing:7321463) by [@chicago925](https://github.com/chicago925), and by the author a [4B desk mount](https://www.printables.com/model/1784141-waveshare-esp32-p4-wifi6-touch-lcd-4b-mount), [3.4C stand](https://www.printables.com/model/1352883-desk-stand-for-waveshare-esp32-p4-wifi6-touch-lcd), [4C stand](https://www.printables.com/model/1520845-desk-stand-for-waveshare-esp32-p4-wifi6-touch-lcd) and [7B stand](https://www.printables.com/model/1977781-waveshare-esp32-p4-wifi6-touch-lcd-7b-desk-stand).

<table align="center">
  <tr>
    <td align="center"><img src="images/3d_printed_stand.jpg" alt="Printed stand holding the square display" width="420"></td>
    <td align="center"><img src="images/round_stand.jpg" alt="Printed stand for the round displays" width="420"></td>
    <td align="center"><img src="images/landscape_stand.jpg" alt="Printed stand for the 7B, seen from behind" width="420"></td>
  </tr>
  <tr>
    <td align="center"><em>4B square</em></td>
    <td align="center"><em>3.4C and 4C round</em></td>
    <td align="center"><em>7B landscape</em></td>
  </tr>
</table>

## Installation

1. On the N.I.N.A. PC, install the [ninaAPI Advanced plugin](https://github.com/christian-photo/ninaAPI) by Christian Palm from the N.I.N.A. plugin manager and enable it. The display cannot work without it.

<p align="center">
  <img src="images/NINA_Plugin.jpg" alt="ninaAPI plugin in the N.I.N.A. plugin manager" width="720">
</p>

2. Download the factory binary for your board (table under [Hardware](#hardware)) from the [Releases page](https://github.com/chvvkumar/ESP32-P4-NINA-Display/releases).
3. Open the [ESP Web Flasher](https://espressif.github.io/esptool-js/) in a Chromium-based browser, connect the board over USB, and flash the file at address `0x0000`. No build environment is needed.

Later updates arrive over the air. Device > System > Firmware checks GitHub releases on a chosen channel (stable, pre-release or alpha) and installs them, or flashes a `.bin` you upload. If a new firmware fails to boot, the bootloader rolls back to the previous one.

> [!NOTE]
> If the board warns about outdated esp-hosted co-processor firmware, flash `update-C6-<board name>.bin` for your board from [`firmware/`](firmware/) at address `0x0000`, for example `update-C6-ESP32-P4-WIFI6-Touch-LCD-4B.bin`. It updates the ESP32-C6 WiFi co-processor to esp-hosted 2.13.1 and shows progress on screen. It replaces the display firmware, so flash the factory binary again when it finishes.
>
> Use only the file for your board: the 7B file does not start on the other boards, and theirs do not start on the 7B. Earlier builds of the 4B and 7B files have run on hardware; the two round files are built and not yet run on a board.

## First-Time Setup

1. On first boot the device broadcasts an access point named after its hostname (default `NINA-DISPLAY`, password `12345678`) and prints the network name, password and address on screen. Join it and open `http://192.168.4.1`.
2. Pick your WiFi network, enter the password and select Connect. The device joins your network and shows its address on screen.
3. Open that address, log in (see [Security](#security)), and add your NINA computers on Pages > N.I.N.A.: enter the host or IP of each PC (up to three). The page adds port 1888 and the API path for you.

The access point is only on while the device has no WiFi connection. It comes back if the connection drops.

## Security

The web UI is protected by a password login (default `changeme123!`, no username). Change it on first use: Device > System > Authentication > Admin Password.

- Every page and API endpoint requires login except the login page, the favicon, the version endpoint and the Spotify OAuth callback. A session lasts 12 hours.
- Scripts can send the password in an `X-Auth-Password` header instead. Wrong passwords on either path feed the same lockout.
- The API returns stored passwords, keys and tokens as `********`. Sending that placeholder back leaves the stored value unchanged.
- Transport is HTTP, not HTTPS. Treat your LAN segment as the trust boundary.

> [!WARNING]
> Login can be turned off on the System tab. With it off, every endpoint is open to anyone on the LAN, including reboot, factory reset and firmware update. Use only on trusted networks.

## Telemetry

The firmware can send an anonymous usage and crash report to the maintainer. Every collected statistic is published on a public statistics page, linked from the System tab.

- Sent: a random device ID (not derived from the MAC address, regenerated on factory reset), firmware version and update channel, boot count, uptime, reset and crash reason, memory, CPU load, chip temperature, WiFi signal strength, and which optional features are enabled.
- Never sent: network names, URLs, hostnames, coordinates, passwords, keys, tokens, or any other value entered on the device. The server does not store IP addresses.
- Fresh installs send telemetry, with an opt-out checkbox on the first-time setup screen. Devices upgraded from earlier firmware send nothing until you enable it.

Change it at any time on the System tab. The "Show exactly what is sent" button there displays the exact report.

## Pages

Enable or disable optional pages from the web UI. Summary, Clock, Settings and System Info are always present. Each page is set up on its own tab under Pages in the web UI. Pages that talk to a server show a connecting state until the first fetch and a "Cannot Reach" state after three missed polls.

| Page | Shows | Needs |
|------|-------|-------|
| [Summary](#summary-and-nina-instance-pages) | One card per connected NINA instance | ninaAPI plugin |
| [NINA instance](#summary-and-nina-instance-pages) | Full session view for one rig, in eight layouts | ninaAPI plugin |
| [Clock](#clock-and-weather) | Clock, current weather and forecast, several faces | Weather provider |
| [Moon](#moon) | 3D Moon with current phase and libration | Location |
| [Spotify](#spotify) | Now Playing with album art and controls | Spotify developer app |
| [AllSky](#allsky) | Four-quadrant environment panel | AllSkyExtraVarsREST |
| [GOES, Solar, Custom Image](#goes-solar-and-custom-image) | Full-screen satellite, solar or any JPEG | Nothing, or an image URL |
| [Weather Radar](#weather-radar) | Animated radar loop, USA or worldwide | Location |
| [Cloud Cover](#cloud-cover) | Animated satellite cloud loop, worldwide | Location |
| [JSON Display](#json-display-and-home-assistant) | Tiles from any JSON URL | A JSON URL |
| [Home Assistant](#json-display-and-home-assistant) | Tiles from entity states | HA URL and token |
| [OctoPrint](#octoprint) | Live print progress, four layouts | OctoPrint server |
| [ADS-B](#ads-b) | Aircraft overhead, with mount pointing | tar1090 or readsb receiver |

### Summary and NINA Instance Pages

The Summary page shows a card for each connected NINA instance: name, filter, target, progress, RMS, HFR, safety state and time to meridian flip. Tap a card to jump to that instance's page.

Each instance page shows the instance name and target, sequence, an exposure arc colored by the active filter, guiding RMS, HFR, star count, flip time, time left on the target, and power (total current and power, plus each dew-heater or PWM channel). After 30 s without fresh data a Last update label appears; after 2 minutes the page dims.

<p align="center">
  <img src="images/summary.jpg" alt="Summary page with one card per instance" width="720">
</p>

<table align="center">
  <tr>
    <td align="center"><img src="images/Ha.jpg" alt="Instance page, Ha filter" width="400"></td>
    <td align="center"><img src="images/Oiii.jpg" alt="Instance page, OIII filter" width="400"></td>
  </tr>
  <tr>
    <td align="center"><em>Instance page, Ha filter</em></td>
    <td align="center"><em>Instance page, OIII filter</em></td>
  </tr>
</table>

On the Dashboard layout every section is tappable:

| Tap area | Opens |
|---|---|
| Header | Full-screen preview of the last captured image, with zoom |
| Sequence box | Sequence detail (container, step, exposure counts) |
| Exposure arc | Camera details and NINA weather data |
| Filter label | Filter wheel (current and available filters) |
| RMS box | RMS history graph with threshold lines |
| HFR box | HFR history graph; long press for the autofocus V-curve |
| Flip time box | Mount (RA/Dec, altitude, azimuth, flip state) |
| Time-left box | Session statistics (exposures, integration time, RMS and HFR best/worst) |
| Stars box | Image statistics (stars, HFR, pixel statistics, capture settings) |
| Power row | Back to the Summary page |

<table align="center">
  <tr>
    <td align="center"><img src="images/autofocus.jpg" alt="Autofocus overlay" width="400"></td>
    <td align="center"><img src="images/image_statistics.jpg" alt="Image statistics overlay" width="400"></td>
  </tr>
  <tr>
    <td align="center"><em>Autofocus overlay</em></td>
    <td align="center"><em>Image statistics overlay</em></td>
  </tr>
  <tr>
    <td align="center"><img src="images/RMS.jpg" alt="RMS history graph" width="400"></td>
    <td align="center"><img src="images/HFR_history.jpg" alt="HFR history graph" width="400"></td>
  </tr>
  <tr>
    <td align="center"><em>RMS history graph</em></td>
    <td align="center"><em>HFR history graph</em></td>
  </tr>
</table>

The instance on screen is polled every 5 s by default (1 to 10 s). The others are polled at a slower rate.

#### Layouts

Choose layouts per instance on Pages > N.I.N.A. Tick one to keep it fixed, or tick several and drag them into order to make the page switch between them, each for a set time (15 to 3600 s, default 60). A panel only offers the layouts it can draw.

| Layout | Panels | Design |
|--------|--------|--------|
| Dashboard (default) | All | The tile grid described above |
| Image-forward | Square, landscape | Captured image in the middle, readings above and below |
| Halo | Round | Captured image fills the circle, exposure ring on the rim, readings on a plate |
| Orbit | Round | Captured image fills the circle, readings between two rings |
| Night rail | All | Readings only, exposure progress on a horizontal rail |
| Two rings | All | Exposure progress as an outer ring, completed subs as an inner ring |
| Horizon | All | 3D night scene with one readout along the ground |
| Horizon (Minimal) | All | The same scene with each reading placed next to what it describes |

On a round panel every layout except the two Horizon ones draws the captured image behind the readings. A short tap steps through four views: image with all readings, image with the safety icon and exposure ring, image alone, readings alone. A long press opens the uncropped image full screen.

The Horizon layouts draw a 3D view of the sky over your site from the real angles and time:

- Bright stars, the constellation around your target, the Moon with its phase, and twilight glow on the Sun's side.
- Your own horizon from the N.I.N.A. profile, with compass letters along the ground.
- The telescope on its pier in the pose the mount reports, with a beam in the current filter color to the point it is aimed at.
- The target's path tonight from rise to set, with the time left on target, a dot for each finished exposure and a tick at the meridian flip.
- A ring around the target that carries the exposure progress and turns wavy when guiding is poor.
- A red dashed skyline and the word Unsafe when the safety monitor reports unsafe.

<table>
  <tr>
    <td align="center"><img src="images/nina_layout_ground.jpg" alt="Horizon layout" width="400"></td>
    <td align="center"><img src="images/nina_layout_in_the_sky.jpg" alt="Horizon (Minimal) layout" width="400"></td>
  </tr>
  <tr>
    <td align="center"><em>Horizon</em></td>
    <td align="center"><em>Horizon (Minimal)</em></td>
  </tr>
</table>

### Clock and Weather

A large clock with current conditions, high and low, humidity, dew point, wind, UV and a 10-hour forecast, in a choice of faces. Open-Meteo needs no key; OpenWeatherMap and Weather Underground need an API key. The location comes from Device > System > Location.

<p align="center">
  <img src="images/clock_classic.jpg" alt="Clock page, Classic layout" width="720">
</p>

<table align="center">
  <tr>
    <td align="center"><img src="images/clock_console92.jpg" alt="Console 92 layout" width="400"></td>
    <td align="center"><img src="images/clock_broadside.jpg" alt="Broadside layout" width="400"></td>
  </tr>
  <tr>
    <td align="center"><em>Console 92</em></td>
    <td align="center"><em>Broadside</em></td>
  </tr>
  <tr>
    <td align="center"><img src="images/clock_evensong.jpg" alt="Evensong layout" width="400"></td>
    <td align="center"><img src="images/clock_blueprint.jpg" alt="Blueprint layout" width="400"></td>
  </tr>
  <tr>
    <td align="center"><em>Evensong</em></td>
    <td align="center"><em>Blueprint</em></td>
  </tr>
  <tr>
    <td align="center"><img src="images/clock_transit_line.jpg" alt="Transit Line layout" width="400"></td>
    <td align="center"><img src="images/clock_night_network.jpg" alt="Night Network layout" width="400"></td>
  </tr>
  <tr>
    <td align="center"><em>Transit Line</em></td>
    <td align="center"><em>Night Network</em></td>
  </tr>
</table>

### Moon

The Moon rendered on the device with the current phase, libration and sub-solar lighting. Drag it to look around, and pick a starfield or glow background.

<table align="center">
  <tr>
    <td align="center"><img src="images/moon.jpg" alt="Moon page, plain background" width="400"></td>
    <td align="center"><img src="images/moon_glow_stars.jpg" alt="Moon page with glow and starfield" width="400"></td>
  </tr>
  <tr>
    <td align="center"><em>Plain black background</em></td>
    <td align="center"><em>Starfield + Glow background</em></td>
  </tr>
</table>

### Spotify

A Now Playing page with album art, track, artist, progress bar, and playback controls that appear on tap. You need a free app at [developer.spotify.com](https://developer.spotify.com) with the redirect URI `http://127.0.0.1:8000/callback`. Pages > Spotify walks you through the login.

<table align="center">
  <tr>
    <td align="center"><img src="images/Spotify_desk.jpg" alt="Spotify Now Playing page" width="400"></td>
    <td align="center"><img src="images/Spotify_overlay.jpg" alt="Spotify page with controls overlay" width="400"></td>
  </tr>
  <tr>
    <td align="center"><em>Now Playing</em></td>
    <td align="center"><em>Controls overlay</em></td>
  </tr>
</table>

### AllSky

A four-quadrant environmental panel (thermal, sky quality, ambient, power) fed from an AllSky camera, with thresholds that color the readings. The data comes from [AllSkyExtraVarsREST](https://github.com/chvvkumar/AllSkyExtraVarsREST), a small service you install on the AllSky Raspberry Pi (`bash install.sh`). On Pages > AllSky, enter its host and port, for example `allskypi5.lan:8080`, and map its fields to the quadrants.

<p align="center">
  <img src="images/allsky.jpg" alt="AllSky page" width="720">
</p>

### GOES, Solar and Custom Image

Three full-screen image pages, each refreshed on an interval:

- GOES: satellite imagery for a chosen region, with optional caption, crop, rotation and flip.
- Solar: NASA SDO and SOHO (AIA wavelengths, HMI continuum and magnetogram, LASCO coronagraphs, EIT) or the NOAA GOES SUVI extreme-UV channels.
- Custom Image: a JPEG from any URL, for example a webcam. JPEG only, up to 1024x1024 pixels and 1 MB. For a source behind a login, enter one request header line such as `Authorization: Bearer <token>`.

<table align="center">
  <tr>
    <td align="center"><img src="images/goes.jpg" alt="GOES satellite page" width="400"></td>
    <td align="center"><img src="images/solar.jpg" alt="Solar page" width="400"></td>
  </tr>
  <tr>
    <td align="center"><em>GOES</em></td>
    <td align="center"><em>Solar</em></td>
  </tr>
</table>

### Weather Radar

An animated radar loop of up to 10 frames. The Radar area setting picks the source:

- USA: NWS radar for a chosen site, a region, the whole CONUS, or Automatic (the site nearest your location). Choose what the echoes are drawn over: the standard NWS map, state lines only (the default), or state and county lines. On the two line-only styles a few sites publish no frame history and show a still picture.
- Worldwide: rain anywhere on Earth over coastlines and borders, centred on your location, with a choice of area and rain colors. Automatic falls back to this map when no US radar site is in range.

<p align="center">
  <img src="images/radar.jpg" alt="Weather Radar page" width="720">
</p>

### Cloud Cover

An animated satellite loop of the cloud cover around your location, anywhere in the world. The page picks the geostationary satellite over your location: GOES East or West, Himawari, or Meteosat. Choose the channel (GeoColor, clean infrared or air mass), the area (about 150 km to 2500 km across) and up to 10 frames. Borders and major roads are drawn over the picture.

The source updates every 10 to 15 minutes and the newest frame is usually 30 to 45 minutes old. Himawari and the Indian Ocean Meteosat have no day-and-night GeoColor, so they show a daylight picture by day and infrared after dark.

<p align="center">
  <img src="images/clouds.jpg" alt="Cloud Cover page" width="720">
</p>

### JSON Display and Home Assistant

Two tile-grid pages. Each tile shows one value with a label and unit, and the web tab previews the layout on the device.

- JSON Display reads any JSON document by URL, with an optional auth header.
- Home Assistant reads entity states from the HA REST API with a base URL and a long-lived access token. This is separate from the [MQTT integration](#mqtt-and-home-assistant-discovery), which publishes the display's own controls to Home Assistant.

<p align="center">
  <img src="images/json.jpg" alt="JSON Display page" width="720">
</p>

### OctoPrint

The current print from an OctoPrint server: progress, time elapsed and remaining, and nozzle and bed temperatures, in four layouts. The picture is the G-code thumbnail (needs the PrusaSlicer Thumbnails plugin) or a printer camera snapshot. Layer count and estimated finish need the DisplayLayerProgress plugin. Tap the page to hide the readings. The display only reads from OctoPrint and never sends commands to the printer.

Setup: Pages > OctoPrint. Enter the server address, then approve the display from OctoPrint or paste an API key.

<p align="center">
  <img src="images/octoprint_hero.jpg" alt="OctoPrint page showing a live print" width="720">
</p>

<table align="center">
  <tr>
    <td align="center"><img src="images/octoprint_grid_preview.jpg" alt="Grid layout" width="400"></td>
    <td align="center"><img src="images/octoprint_immersive_preview.jpg" alt="Immersive image layout" width="400"></td>
  </tr>
  <tr>
    <td align="center"><em>Grid</em></td>
    <td align="center"><em>Immersive image</em></td>
  </tr>
  <tr>
    <td align="center"><img src="images/octoprint_overlay_preview.jpg" alt="Floating overlay layout" width="400"></td>
    <td align="center"><img src="images/octoprint_letterbox_preview.jpg" alt="Letterbox layout" width="400"></td>
  </tr>
  <tr>
    <td align="center"><em>Floating overlay</em></td>
    <td align="center"><em>Letterbox</em></td>
  </tr>
</table>

### ADS-B

The aircraft your own tar1090 or readsb receiver is hearing, with the direction each connected NINA mount is pointing marked on the same picture. Aircraft positions never leave your network. The only internet lookup is the optional origin-destination route for each callsign.

Tap to cycle three views: Sky Dome (the sky as seen looking up), Radar Scope (a flat map out to a chosen range) and Board (a list of the nearest aircraft). Aircraft are colored by altitude, military contacts are squares, and an emergency squawk gets a red halo. Drag the Sky Dome or Radar Scope to put a chosen compass direction at the top, so the screen matches the view out of a window.

<table align="center">
  <tr>
    <td align="center"><img src="images/adsb_scope.jpg" alt="Radar Scope view with aircraft arrows and range rings" width="400"></td>
    <td align="center"><img src="images/adsb_board.jpg" alt="Board view listing the nearest aircraft with routes and altitudes" width="400"></td>
  </tr>
  <tr>
    <td align="center"><em>Radar Scope</em></td>
    <td align="center"><em>Board</em></td>
  </tr>
</table>

### On-Device Settings and System Info

The Settings page covers display, WiFi, behavior and system options on the device, including Reboot and Factory Reset. The web UI has the full set. The System Info page reports hostname, IP addresses, WiFi signal, memory, chip and IDF version, and uptime.

<table align="center">
  <tr>
    <td align="center"><img src="images/display_settings.jpg" alt="On-device Settings page" width="400"></td>
    <td align="center"><img src="images/systemstats.jpg" alt="System Info page" width="400"></td>
  </tr>
  <tr>
    <td align="center"><em>On-device Settings</em></td>
    <td align="center"><em>System Info</em></td>
  </tr>
</table>

## Navigation and Home Page

Swipe left or right to change pages, or press the BOOT button to advance. The display picks a page on its own. A swipe or tap takes over for a configurable time (default 10 s), after which it returns to its automatic choice. Device > Behavior > Page Navigation holds the controls:

- Home Page: the page the display settles on when nothing else applies. When it is a NINA instance, the display returns there whenever that instance is online. With several instances online and the Home instance not among them, it shows the Summary page. An option keeps the Home Page on screen even while instances are connected.
- Auto Cycle: rotate through a chosen, ordered list of pages on an interval, with an instant, fade or slide transition, optionally skipping disconnected instances.
- Switch page when no connections: show a chosen page while every enabled NINA instance is disconnected.

The web Home page and the API can also send the display to any page. See [Web API](#web-api).

## Themes

Nine dark themes and 13 widget styles, on Device > Display. Changes apply instantly. A text brightness slider dims all theme colors for dark-site use, separately from the backlight. The Red Night theme also recolors the image pages.

Filter colors are set per instance on Pages > N.I.N.A. Filters reported by NINA are added automatically. RMS and HFR thresholds are set there too, so out-of-range values shift from green to amber to red.

## Notifications and Voice Alerts

Toast pop-ups report equipment connects and disconnects and sequence, focuser, mount, meridian flip, guider, safety, error, profile, dome and flat device events. Device > Behavior > Notifications sets the duration, border flash alerts on RMS, HFR or safety breaches, and per-category pop-up and voice toggles.

<table align="center">
  <tr>
    <td align="center"><img src="images/cam_notifications.jpg" alt="Camera connected toast" width="400"></td>
    <td align="center"><img src="images/unsafe_safety_notifications.jpg" alt="Unsafe safety toast" width="400"></td>
  </tr>
  <tr>
    <td align="center"><em>Camera connected</em></td>
    <td align="center"><em>Safety monitor unsafe</em></td>
  </tr>
</table>

Voice alerts play pre-rendered clips through the onboard speaker, with no network or cloud service. They announce threshold breaches ("Warning, NINA one, HFR, two point five, above limit"), NINA connects and disconnects, and the event categories above. Volume, a brief phrasing, repeat interval and per-category toggles are on Device > Behavior, and each NINA instance can be muted separately.

Device > Voice Clips replaces any of the 47 built-in clips with your own recordings (mp3, m4a, wav or ogg; 10 seconds per clip, 4 MB in total). Clips survive firmware updates.

## Web UI

Open the device's address in a browser. The Home page shows device health, explains why the panel is on its current page, lists NINA connections and integrations, and sends the panel to any enabled page with one tap.

Settings are at `/config` in three sections: Pages (one tab per page), Device (Display, Behavior, Voice Clips, System) and Tools (Logs, Backup, API). Changes apply to the display as a live preview and persist when you select Save.

<p align="center">
  <img src="images/web_home.jpg" alt="Web UI home page" width="720">
</p>

<table align="center">
  <tr>
    <td align="center"><img src="images/settings_nina.jpg" alt="Pages section, N.I.N.A. tab" width="400"></td>
    <td align="center"><img src="images/settings_behavior.jpg" alt="Device section, Behavior tab" width="400"></td>
  </tr>
  <tr>
    <td align="center"><em>Pages > N.I.N.A.</em></td>
    <td align="center"><em>Device > Behavior</em></td>
  </tr>
</table>

Tools > Backup exports the configuration as a file, restores it with per-setting checkboxes, and can pull settings from another display on the network.

### MQTT and Home Assistant Discovery

Device > System > MQTT points the display at your broker. It publishes its own controls with Home Assistant auto-discovery: screen brightness and text brightness as dimmable lights, a reboot button, an uptime sensor and an availability topic. NINA session data is not published over MQTT.

## Web API

The device serves an HTTP API on port 80. Tools > API documents the main endpoints with `curl` examples pre-filled with your device's address. While login is enabled, requests need the session cookie from `POST /api/login` or an `X-Auth-Password` header.

- `GET /api/status`: device health, the current page and why it is showing. `GET /api/nina/status` reports the NINA connections.
- `GET /api/pages`: the page list with ids and slugs. `GET` or `POST /api/navigate?ref=<slug>` sends the display to a page.
- `/api/control/list`, `get`, `toggle`, `cycle`, `set`, `adjust`: read and change brightness, theme, page and other controls from automation or a macro keypad.
- `GET /api/screenshot`: a live JPEG of the display.

```bash
curl -H "X-Auth-Password: <password>" -o screenshot.jpg http://<device-ip>/api/screenshot
```

## Power and Display

- Deep sleep (Device > System): long-press BOOT to power off, an optional wake timer, and auto power-off after an extended disconnection from all NINA instances.
- Screen sleep (Device > Display): blank the backlight after an idle timeout. Touch wakes the screen.
- Screen rotation and backlight level, applied live. Square and round panels rotate in 90 degree steps; the 7B turns upside down only.
- WiFi transmit power cap (Device > System). Lowering it can cure brief teal or green screen flashes on boards whose supply sags during WiFi bursts. Too low a value can make the device unreachable, so confirm the page still responds before saving.

## Diagnostics

- Tools > Logs: live device log, crash log and core dump download. Raw endpoints: `/api/logs`, `/api/crashlog`, `/api/coredump`.
- `GET /api/events`: recent event history.
- Debug mode (Device > System) turns on the performance monitor and `GET /api/perf`.
- Demo mode generates simulated session data, so you can try the pages without a live NINA connection.

## Building from Source

Standard ESP-IDF 5.5.7 project. Each panel shape is a separate build:

```bash
idf.py -B build_square -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.square" -DSDKCONFIG=build_square/sdkconfig build
idf.py -B build_round  -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.round"  -DSDKCONFIG=build_round/sdkconfig  build
idf.py -B build_landscape -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.landscape" -DSDKCONFIG=build_landscape/sdkconfig build
```

On Windows, `build_firmware.ps1 -Family square|round|landscape` builds a family and, with `-OTA -Devices <host>`, pushes it to devices. The landscape build targets ESP32-P4 chip revision 3.0 or later; square and round target earlier revisions. See `CLAUDE.md` for the architecture and conventions.

## Troubleshooting

- The `NINA-DISPLAY` access point does not appear: it is only on while the device has no WiFi connection. If the display is already on your network, open its address instead.
- The OTA said success but nothing changed: a firmware that crashes before it finishes booting is rolled back. Flash the factory binary over USB if the device stays on the old version.
- NINA shows offline although the PC is reachable: confirm the ninaAPI Advanced plugin is installed and enabled, that it listens on port 1888, and that the Windows firewall allows the port.
- Lost the admin password: on the device, swipe to Settings > System and select Factory Reset. This erases all settings.

## Acknowledgements

- [Christian Palm](https://github.com/christian-photo) for the [ninaAPI Advanced plugin](https://github.com/christian-photo/ninaAPI).
- [@chicago925](https://github.com/chicago925) for the 3D printed stand ([#116](https://github.com/chvvkumar/ESP32-P4-NINA-Display/issues/116)).
- Waveshare for the board support packages.
- [LVGL](https://lvgl.io/), [stb_image](https://github.com/nothings/stb), [tgx](https://github.com/vindar/tgx) for the moon sphere renderer, Espressif esp-hosted and esp_wifi_remote for the ESP32-C6 WiFi link, and SVOX Pico TTS (esp-picotts) for the voice clips.
- NASA GIBS and EUMETSAT EUMETView for the Cloud Cover imagery, NASA SDO and SOHO for the solar imagery, NOAA GOES SUVI (rendered by Helioviewer) for the extreme-UV solar bands, NOAA and the NWS for radar and GOES imagery, and RainViewer and NASA GIBS for the worldwide radar map.
- Open-Meteo, OpenWeatherMap and Weather Underground for weather data.
- NASA's Scientific Visualization Studio for the [CGI Moon Kit](https://svs.gsfc.nasa.gov/4720) lunar surface maps (visualizer Ernie Wright, USRA; scientist Noah Petro, NASA/GSFC), built from Lunar Reconnaissance Orbiter LROC WAC and LOLA data.
