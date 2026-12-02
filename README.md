# PS4 Catalog

A lightweight, self-contained PS4 web catalog payload written in C (`ps4-payload-sdk`). It embeds its entire dark-mode web UI inside a single `.elf` binary, allowing you to load custom `GAMES.json` feeds, cache catalogs locally, save session cookies for authenticated downloads, download `.pkg` files directly to `/data/pkg` in the background, and queue them for installation on your PS4.

## Screenshots

| Catalog Grid & Search | Session Cookie & Filters | `/data/pkg` Local Manager |
| :---: | :---: | :---: |
| ![Catalog Grid](1.png) | ![Session Cookie & Filters](2.png) | ![Local Package Manager](3.png) |

## Features

- **Bring-Your-Own `GAMES.json` Feed Loader & Caching**:
  - Paste any remote catalog JSON URL (`https://.../GAMES.json`) to load immediately, or enter a URL manually and click **Load Feed**.
  - Streams and caches your feed directly to `/data/ps4-catalog/catalog_cache.json` and browser `localStorage` for instant reloads without re-downloading metadata, with **Refresh** and **Clear Cache** controls.
  - Supports both array-based JSON lists and object-mapped `DATA` feeds with lazy-loaded cover art, Title ID (`CUSA`), region, version, file size, and minimum firmware tags.
- **Session Cookie Authentication**:
  - Save your session cookie (`logged-in-user=...; logged-in-sig=...` or Netscape `cookies.txt` format) directly to `/data/ps4-catalog/cookie.txt` so background `libcurl` downloads can access authenticated or account-gated links.
- **Background `.pkg` Downloader & Local Package Manager**:
  - Downloads `.pkg` files directly into `/data/pkg/` on your PS4 in a background thread with live progress updates and on-screen PS4 notifications.
  - Built-in `/data/pkg` file browser lets you view completed packages, delete files, or queue them directly for installation via `libSceBgft` / `libSceAppInstUtil`.
- **Fast Search, Filtering & Sorting**:
  - Zero-network instant filtering by game title or `CUSA` Title ID (press `/` to focus search).
  - Filter by region (`ALL`, `USA`, `EUR`, `JAP`, `ASI`).
  - Sort alphabetically (`A → Z`, `Z → A`) or by file size (`Largest First`, `Smallest First`).
  - Switch between **Grid View** and compact **List View**.
- **Clean Payload Control**:
  - Stop active downloads cleanly or shut down the background HTTP server at any time using the **Stop Payload** button (or kill port `8001`).

## `GAMES.json` Format

Your JSON feed can be structured as an array of objects or a `DATA` dictionary:

```json
{
  "DATA": {
    "https://example.com": {
      "name": "Example Title",
      "title_id": "CUSA00001",
      "region": "USA",
      "version": "1.00",
      "size": 10737418240,
      "min_fw": "9.00",
      "cover_url": "https://example.com"
    }
  }
}
```
## Building

Requires [`ps4-payload-sdk`](https://github.com/ps4-payload-dev/sdk), static `libcurl` + `mbedtls` + `zlib`, and `xxd`:

```bash
export SDK=/path/to/ps4-payload-sdk
make
```

This embeds `web/index.html` into `web_ui.h` and compiles **`ps4-catalog.elf`**.

## Usage

1. Enable **BinLoader Server** in GoldHEN Settings on your PS4.
2. Send `ps4-catalog.elf` to your PS4 (port `9090`):
   ```bash
   socat -u FILE:ps4-catalog.elf TCP:<PS4_IP>:9090
   ```
   *(or using `nc`: `nc -w 2 <PS4_IP> 9090 < ps4-catalog.elf`)*
3. A PS4 notification will display the local server URLs:
   ```text
   Catalog UI: http://<PS4_IP>:8000
   or http://127.0.0.1:8000 (Kill: 8001)
   ```
4. Open `http://<PS4_IP>:8000` (on PC/phone) or `http://127.0.0.1:8000` (on the PS4 browser).
5. Optionally save your session cookie if your feed links require authentication, then paste your `GAMES.json` URL into the feed bar to load, download, and install packages.

## Disclaimer & Legal Notice

This project is strictly a **user-supplied JSON catalog viewer, local HTTP server, and package manager**, provided "as is" without warranty of any kind. The author does not include, host, distribute, endorse, or facilitate any games, copyrighted files, `GAMES.json` feeds, or unlawful activity. Users are solely responsible for the content of the feeds they load and for ensuring that any links and files accessed with this software comply with applicable laws in their jurisdiction.

---

## Credits & License

- **Dependencies:** Statically linked with [OpenSSL 4.1.0](https://www.openssl.org/), [libevent 2.1.13-stable](https://github.com/libevent/libevent), [mbedTLS](https://github.com/Mbed-TLS/mbedtls.git), [curl](https://github.com/curl/curl.git) and [zlib 1.4](https://zlib.net).
- **SDK:** [ps4-payload-dev / ps4-payload-sdk](https://github.com/ps4-payload-dev/sdk).
- **License:** **GPL-3.0-or-later**.

---

## Credits & License
- **SDK:** [ps4-payload-dev / ps4-payload-sdk](https://github.com/ps4-payload-dev/sdk).
- **License:** **GPL-3.0-or-later**

---

## Support / Donations

If **PS4 Catalog** helped you organize and manage your custom feeds and you'd like to support further PS4 homebrew development:

- **Bitcoin (BTC):** `bc1qt9wxjtq6th3nxmkwg5pa8jhskrn29z6zd7nvum`

Starring the repository (⭐) or sharing test results on other PS4 firmwares also helps a lot!
