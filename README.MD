# Rat-trap annunciator

This project is an Arduino UNO R4 WiFi listener and local annunciator for a
remote rat-trap monitor. The monitor reports trap state, signal strength, and
input-voltage readings over HTTP. The annunciator shows state and heartbeat
health on the built-in LED matrix, sounds alerts on a speaker, serves a small
HTTP API, and maintains its real-time clock (RTC) from NTP.

## Hardware and build

- **Board:** Arduino UNO R4 WiFi
- **Speaker output:** pin 11
- **Network-mode selection:** pin 8 is read once during startup with
  `INPUT_PULLUP`; a HIGH reading selects access-point (AP) mode, and LOW
  selects station (STA) mode. Pin 7 is driven LOW as the mode-test/jumper
  output. Select the mode before powering or resetting the board.
- **Display:** the UNO R4 WiFi built-in 12 × 8 LED matrix
- **Serial monitor:** 115200 baud

Build and upload with PlatformIO using the `uno_r4_wifi` environment:

```sh
pio run -e uno_r4_wifi
pio run -e uno_r4_wifi -t upload
pio device monitor -b 115200
```

Configure station/AP credentials and the station/AP IP settings in
`include/secrets.h`. Keep real credentials private; do not commit them to a
public repository.

## Network modes and health checks

In **STA mode**, the device joins the configured wireless network with the
configured static IP and starts the HTTP server on port 80. In **AP mode**, it
creates its own network at the configured AP address and starts the same
server. Check the serial log for the active address after startup.

AP mode still needs a station connection for NTP. At boot, the device first
tries STA mode to synchronize the RTC; if AP mode was selected, it then
switches to AP mode for normal operation. Periodic RTC refreshes in AP mode
also switch temporarily to STA (without starting an HTTP listener), then
return to AP mode.

Network checks run every 10 seconds:

- In STA mode, any status other than `WL_CONNECTED` triggers a reconnect and
  server reinitialization attempt.
- In AP mode, `WL_AP_LISTENING` and `WL_AP_CONNECTED` are considered healthy.
  An unexpected AP status triggers a restart. If status reporting temporarily
  returns `WL_NO_MODULE` after the AP has started successfully, the device
  logs the condition and keeps the AP rather than tearing it down.
- A network transition stops the old server before configuring the new mode.
  STA connection attempts are bounded at about 10 seconds. Failed server
  startup can cause a WiFi-module reset, rate-limited to once per minute.

This is a local interface-health check: it checks WiFi/module status and
whether the server starts, but it does not continuously test internet access
or probe the remote monitor. The monitor heartbeat timeout (below) is the
separate check for missing monitor reports. NTP synchronization needs working
station connectivity, DNS, and access to `pool.ntp.org` over UDP port 123.

## RTC synchronization and local time

The board's RA4M1 built-in RTC is initialized at startup. The firmware requests
an NTP packet from `pool.ntp.org`, waits up to two seconds for a complete
48-byte reply, converts UTC to US Central time (Chicago, including the
implemented daylight-saving transition rules), and sets the RTC to that local
time. A successful sync logs the RTC value before and after the update and the
measured drift.

The LOCO RTC frequency comparison is set to `260` to compensate for measured
clock gain (about 69.9 seconds per hour in the initial measurement). The value
is also applied after a successful NTP sync. The early hardware check showed
zero reported drift after a little over 61 minutes, but that is only one
measurement; verify calibration on the target board over longer intervals.

After startup, refreshes are due every 61 minutes from the previous sync
attempt. Failed or deferred synchronization is retried after at least one
minute. A refresh waits until 60 seconds have passed since the most recent
HTTP GET, so normal requests do not coincide with a clock update. This quiet
period applies to all GET requests, not only state changes. If AP mode is
active, the device returns to AP mode after the attempt.

The `/report` event timestamps are formatted as local Chicago time to minute
precision. The `X-Server-Time` response header contains the RTC's current
epoch-seconds value; because the RTC is set to local wall time, treat it as the
device clock value rather than a guaranteed UTC Unix timestamp.

## Monitor heartbeat and trap state

The heartbeat timer starts at boot and is reset only by a valid `/status` or
`/alert` request with `state=set` or `state=tripped`. `/ping` and `/report` do
not count as monitor heartbeats. If no valid state update arrives for 7.5
minutes, the device enters a timeout state:

- The LED matrix switches to a no-heartbeat animation.
- Unless an alarm is active, the speaker sounds a pulsed low tone for up to
  60 seconds.
- The displayed/reportable state preserves the last trap state as
  `TRIPPED_TIMEOUT` or `SET_TIMEOUT`; with no prior recognized state it is
  `TIMEOUT`.

The timeout is checked repeatedly, so it is re-announced at 7.5-minute
intervals while updates remain absent. A subsequent valid state update resets
the timer and restores the normal state display. `NONE` is the initial state.

## HTTP GET API

The server accepts **GET** requests on port 80. The monitor can include
`rssi`, `vraw`, and `vin` query parameters with state updates. These are the
remote monitor's reported values; the annunciator does not measure the
monitor's battery directly.

| Request | Purpose |
| --- | --- |
| `GET /status?state=set` | Report a set/normal state and reset the heartbeat timer. |
| `GET /status?state=tripped` | Report a tripped state and reset the heartbeat timer. |
| `GET /alert?state=set` or `GET /alert?state=tripped` | Alert route with the same accepted states and optional parameters. See the implementation note below. |
| `GET /report` | Return the current state, local address, RSSI details, last SET/TRIPPED/HEARTBEAT timestamps, and latest reported `vIn`. Does not reset the heartbeat timer. |
| `GET /ping` | Intended as a simple `PONG` response; does not reset the heartbeat timer. See the implementation note below. |

Example monitor requests:

```text
GET /status?state=tripped&rssi=-62&vraw=12.31&vin=12.4 HTTP/1.1
GET /status?state=set&rssi=-58&vraw=12.65&vin=12.6 HTTP/1.1
```

`state` is required on `/status` and `/alert` and accepts `set` or `tripped`
(case-insensitive). The optional `rssi` is parsed as an integer; `vraw` and
`vin` are parsed as floating-point values. Invalid optional numeric values are
logged and ignored. `rssi` is the remote-reported signal strength, while
`vin` is the remote-reported voltage used for low-voltage behavior. `vraw` is
retained for serial diagnostics. The report's remote RSSI current/min/max
values and latest `vIn` are in-memory statistics and are not persisted across
restarts. The current RSSI min/max update logic should be reviewed: when a
sample establishes a new minimum, that same sample is not considered for the
maximum, so the reported maximum can be wrong.

Responses are plain text and include `Content-Length`, `Connection: close`,
and `X-Server-Time` headers. The implementation uses these status codes for
request errors:

- `400 Bad Request`: missing/oversized state parameter or invalid state.
- `404 Not Found`: unknown URI (also returned for favicon requests).
- `405 Method Not Allowed`: method other than GET.
- `408 Request Timeout`: empty/timed-out request line.
- `414 URI Too Long`: request line exceeds the supported buffer.
- `500 Internal Server Error`: response/address formatting failure.

### Current endpoint caveats

- The `/ping` handler currently does not return from URI processing after
  sending `PONG`; it can continue into state-parameter validation and attempt a
  second response. Do not rely on it as a clean health probe without correcting
  that dispatch behavior.
- Although separate alert handlers exist, the current request dispatcher sends
  `/alert` state changes through the status handlers. Consequently, the
  alert-specific state/active-alarm behavior is not engaged by that route as
  written. The response text still identifies the request as an alert.

## LED matrix

The built-in matrix runs a startup animation, then uses animated sequences to
show the trap and heartbeat state. A tripped state uses the caught/tripped
animation; a set state uses a heartbeat animation. A timeout uses the
no-heartbeat animation. Set and timeout sequences also encode the latest
reported `vin` in battery-level variants, including a distinct low-voltage
pattern. Exact displayed voltage is not measured or shown as text.

The code includes nominal battery artwork for 9.5 V through 12.5 V and a
low-voltage variant. Currently, the `vin <= 10.5 V` test selects the low
variant before several lower-voltage branches, making some of those nominal
9.5–10.5 V sequences unreachable. Before the first `vin` sample, the stored
value is 0.0 V, so a set/timeout display also selects the low-voltage pattern
even though low-voltage audio is correctly gated until a sample arrives.
Review those thresholds if every battery level should have its own pattern.

## Audio and low-voltage alerts

Audio is generated on pin 11 with non-blocking tone timing in the main loop:

- A tripped status sounds alternating 440 Hz / 880 Hz segments, switching
  every 300 ms, until a set status silences it.
- If a `vin` sample is below 10.5 V, an 880 Hz low-voltage chirp alternates
  with silence in 500 ms segments. It continues until a later sample is above
  10.5 V. This indication takes priority over a tripped tone; if the trap is
  still tripped when voltage recovers, the tripped tone resumes.
- A heartbeat timeout, when no alarm is active, sounds a pulsed 220 Hz tone
  for up to 60 seconds.
- A set status silences an active tone. Low-voltage audio requires that at
  least one `vin` sample has been received.

Event messages and the most recently received values are also logged to the
115200-baud serial console, which is useful when commissioning network,
time-sync, or remote-monitor behavior.
