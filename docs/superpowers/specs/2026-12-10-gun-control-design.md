# Gun control in the laptop UI — design (short)

## Intent
Control the gun ESP32 (`gun_firmware/gun_firmware.ino`, a separate board from
the car's ESP32-CAM) from `ui_laptop_control.html`: Space fires one shot, and
a scroll-wheel control tilts the gun up/down. Firing is always a manual
keypress or click.

## Goals / non-goals / anti-goals
- Goal: drive the car, fire, and tilt from one page with the laptop on one WiFi network.
- Non-goal: any link between firing and autonomy or detection. The bridge and
  `autonomy/` stay untouched and never call the gun.
- Anti-goal: a held or repeated key, or a burst of scroll events, causing extra
  shots or flooding the gun board.

## Constraints
- The laptop can join only one WiFi network. The car runs an open AP
  `ESP32-CAM Robot` at `192.168.4.1`.
- The gun firmware currently runs its own AP, also at `192.168.4.1`.

## Approaches
- **A. The gun joins the car's AP as a station with a static IP (picked).**
  Small firmware change, no new hardware, the page talks to both boards directly.
- B. The bridge relays gun commands. Needs a second WiFi adapter on the laptop.
- C. Merge the gun into the car firmware. The ESP32-CAM has too few free pins.

## Design
### Gun firmware (`gun_firmware/gun_firmware.ino`)
- Replace `WiFi.softAP` with `WiFi.mode(WIFI_STA)` + `WiFi.config(192.168.4.2,
  gateway 192.168.4.1, 255.255.255.0)` + `WiFi.begin("ESP32-CAM Robot", "")`.
  Reconnect if the link drops.
- `/servo`: clamp `pos` to 0–180 (my call: the angle limits are constants at the
  top, so they can be narrowed to the mount's physical range).
- `/fire`: ignore any request within 300 ms of the last shot (my call), so
  duplicate requests can't double-fire.
- Add `Access-Control-Allow-Origin: *` to replies (my call), so the page can
  tell whether a shot actually got a reply.
- Keep the built-in web UI at `/` for standalone testing.

### Laptop UI (`ui_laptop_control.html` / `.css`)
- `GUN_IP = '192.168.4.2'` next to `ROBOT_IP`.
- Space and the Shoot button send `GET /fire` to the gun instead of `/shoot`
  to the car. One shot per physical press (the existing `e.repeat` guard).
  The Shoot status row shows "fired" on a 200 reply and "no reply" on
  error or timeout.
- A new **Tilt** panel: a vertical gauge with the current angle (default 90°).
  The mouse wheel over the panel moves it 3° per notch (my call); the gauge
  can also be dragged. The page clamps the value to 0–180 and sends
  `/servo?pos=N` at most every 50 ms, always sending the final value.
  Scroll over the panel doesn't scroll the page.
- The keyboard map gets a "scroll — gun tilt" entry.

## Left to the builder
Exact panel placement and styling, consistent with the existing panels.
