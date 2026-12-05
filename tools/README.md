# Remote pipeline: GitHub updates and the shared Sheet

The board runs on wall power at one teammate's house, on that house's Wi-Fi.
Nobody can connect *to* it (it is behind a home router), so it does all the
calling out:

```text
 push to main ──▶ GitHub Actions ──▶ `firmware` branch ◀── board checks every minute,
                  (tests, build)     (firmware.bin,         installs, reboots
                                      version.txt)
 board ──▶ every reading (once a minute) ──▶ Google Sheet ◀── whole team reads
```

Nothing secret is in the repo or the firmware image. The Wi-Fi password, the
Sheet URL and the GitHub token are typed into the board once over USB and
stay in its flash.

## One-time setup

### 1. The Google Sheet (one person, about 5 minutes)

1. Create a Google Sheet and share it with the team.
2. **Extensions → Apps Script.** Replace the editor's contents with
   [google-sheet/Code.gs](google-sheet/Code.gs) and save.
3. **Deploy → New deployment →** gear icon **→ Web app.**
   Execute as **Me**, Who has access **Anyone**. Deploy and allow access.
4. Copy the **Web app URL** (it ends in `/exec`). Keep it private: anyone
   with it can add rows.

Check it: open the URL in a browser. You should see `{"rows":0,...}`.

If you change `Code.gs` later, use **Deploy → Manage deployments → Edit →
New version**; that keeps the same URL.

### 2. The GitHub token (the repo owner, nicorox247, about 2 minutes)

The repo is private, so the board needs a token to read the firmware. Only
the repo owner can create one scoped to this repo.

1. GitHub → **Settings → Developer settings → Personal access tokens →
   Fine-grained tokens → Generate new token.**
2. Resource owner: **nicorox247**. Repository access: **Only select repositories →
   gale**. Permissions: **Contents: Read-only**, nothing else. Expiration:
   after the course ends.
3. Copy the token (`github_pat_...`) and send it privately to whoever sets up
   the board.

It can read this one repo and do nothing else. Revoke it any time from the
same page; the board then simply stops updating.

### 3. The board (the person at the house, about 10 minutes)

You need the house Wi-Fi name and password (2.4 GHz, a normal password, not a
captive-portal or enterprise login), the Sheet URL and the token.

1. Plug the board into a laptop by USB (the COM/UART port) and flash it once:

   ```sh
   source .venv/bin/activate
   pio run -t upload
   pio device monitor
   ```

2. **Either** let a script type the settings for you: close the monitor,
   then

   ```sh
   cp .env.example .env      # once; fill in your values (.env is git-ignored)
   python tools/provision.py
   ```

   It stores what `.env` lists, reboots the board and checks the result.
   **Or** type them yourself in the monitor, each line followed by Enter:

   ```text
   set ssid Your Network Name
   set pass your-wifi-password
   set url https://script.google.com/macros/s/.../exec
   set token github_pat_...
   reboot
   ```

   The board answers `# saved ... (hidden)` for secrets; it never prints them
   back. `show` lists the saved settings (marked `reboot to apply` until you
   reboot), the live Wi-Fi status with IP and signal strength, whether the
   clock has synced over the internet, and the firmware version.

3. After the reboot, check for:

   ```text
   # wifi: connected, IP 192.168.x.x
   # ntp: synced
   ```

   Then a minute later a new row should appear in the Sheet.

4. About 30 seconds after boot the board checks GitHub. A USB build is
   version `dev`, so it downloads the latest `main` build, reboots into it,
   and prints `# firmware: <commit>`. From now on it follows `main` on its own.
5. Unplug from the laptop, plug into a USB wall charger, and put it in its
   spot.

## Day to day

**Ship firmware:** merge or push to `main`. Only changes under `src/`,
`lib/`, `include/` or `platformio.ini` publish a build; docs, tools and
server changes do not, so they never make the board reboot. GitHub Actions runs the host
tests, builds and publishes (see the repo's **Actions** tab). If a test
fails, nothing is published. The board checks once a minute, so it installs
the build about a minute after the Actions run finishes. Confirm it in the Sheet: the `fw` column changes to the new commit
id, and `seq` restarts at 0 (that marks the reboot).

**Check it's working:** open the Sheet. One row per minute. `ok` = `TRUE`,
`p_hpa` around 1000-1030. Gaps in `seq` = lost readings; `seq` back to 0 = a
reboot.

**Get the data:** File → Download → CSV, or read the Sheet from Python.

## What happens when a build is bad

Each update goes into the board's spare app slot; the running firmware is not
touched until the new one is complete.

- The new firmware must **reach GitHub within 15 minutes** of booting. Then
  it is confirmed and kept.
- If it **crashes or hangs** (watchdog reset) before that, or **misses the
  deadline**, the board goes back to the previous firmware by itself and
  remembers the bad version, so it does not install it again.
- The fix is a new push to `main`. The board installs any version it has
  not rejected.

What rollback cannot catch: firmware that runs and reaches GitHub but
measures wrongly. Watch the Sheet after each update.

If the house Wi-Fi is down for the whole 15 minutes after an update, a good
build is rolled back too. It comes back with the next push, or immediately
with `update` typed over USB (which also retries a rejected version).

## Local options

- **USB only:** with no `ssid` stored the board just prints readings on USB,
  and `python server/serial_logger.py` logs them, as before.
- **A Mac on the same network instead of the Sheet:** `set url
  http://<mac-ip>:8000/ingest` and run `server/receiver.py`. Pair it with
  `dashboard/` for live charts and a device-health view instead of reading
  raw rows — see [dashboard/README.md](../dashboard/README.md).

## Troubleshooting

| Symptom | Likely cause |
| --- | --- |
| `# wifi: not connected yet` | Wrong SSID or password (check `show`), or a 5 GHz-only network |
| `# upload: POST returned -1` | No internet, or a wrong URL (`set url` again) |
| `# upload: POST returned 401` or `404` | The Sheet deployment's access isn't **Anyone**, or the deployment was deleted |
| `# update: check failed (... detail -1)` | No internet, or GitHub unreachable |
| `# update: check failed` with Wi-Fi fine | Token expired, revoked or lacking Contents: Read |
| No new firmware after a push | The Actions run failed (tests or build): check the Actions tab |
