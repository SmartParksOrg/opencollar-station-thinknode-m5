# Using the device

How to use a ThinkNode M5 with this firmware by its screen and its two buttons. Everything else is set from the Manage page of the station app.

The pictures are drawn by the firmware's own screen code, with made-up values. `tools/make_screen_pictures.py` makes them, and a host test fails when a screen changes without its picture.

## The controls

| Control | What it does |
| --- | --- |
| Knob on top | Switches the device on and off, and sets how bright the front light is |
| Button ">" | A short press lights the screen for half a minute. Held for a second and a half: Bluetooth on, or off |
| Button "O" | Held for a second and a half: the menu. A short press outside the menu does nothing, so nothing changes by accident |
| GPS switch on the side | Off lets the GNSS receiver sleep; on wakes it |

In the menu ">" goes to the next line and "O" chooses it. A menu nobody touches closes after half a minute.

## The status screen

![The status screen](screens/status.png)

| Line | Meaning |
| --- | --- |
| Mode | LP1 monitor, LP0 listen, LP0 station or LP0 tracker |
| State | What the device is doing: listening, or a step of an LP0 visit |
| Saved, Heard | Frames kept in flash for a host, and frames received since start |
| GNSS | How the receiver is doing: searching, a fix with its satellites, asleep after a fix, or switched off |
| Last, RSSI, SNR | The address of the last sender, and how well it came in |
| Batt | The battery voltage, and USB when the cable gives power |
| Time | The time in UTC and where it comes from: gnss, rtc (the clock chip) or host (the app) |
| Below | The station EUI, the firmware version, BT when Bluetooth is on, and RX+TX for a firmware that can transmit |

The screen follows changes about once a minute, and at once when a mode is chosen or the GPS switch is moved.

## The menu

![The menu](screens/menu.png)

Hold "O" to open it. Back, on the last line, returns to the status screen.

### Actions

![Actions for a tracker](screens/actions.png)

What can be done now. For a tracker: "send now" makes a status report, takes a new GNSS fix and looks for a station at once. In the other modes this page holds only Back.

### GNSS

![The GNSS screen](screens/gnss.png)

The receiver's state, the satellites it uses, how far the position may be off, the position, how old the fix is, and the time. ">" draws it again, "O" goes back. By default the receiver sleeps for half an hour after a fix to save power; "always on" in the settings keeps it awake.

### Settings

![The settings](screens/settings.png)

| Line | Choice |
| --- | --- |
| Mode | Opens the list of modes |
| Bluetooth | On for ten minutes, or off |
| GNSS | Saving power, or always on |
| LP0 power | The transmit power: 2, 10, 14 or 22 dBm. Choose what the place allows |
| Sound | A short sound for every frame an LP0 station stores. Off unless switched on |

A value changes when its line is chosen, and the screen shows the new one.

### Mode

![The modes](screens/mode.png)

The modes this device can run; the one in use has a mark. LP0 station and LP0 tracker show once the device has its cluster key. Cancel goes back without a change.

### About

![The About screen](screens/about.png)

Whose firmware this is and which version runs.

## Bluetooth

![The Bluetooth code](screens/code.png)

Hold ">" until this screen shows. Type the four digits on the Manage page, under Bluetooth. The code is new every time Bluetooth is switched on, and three wrong codes switch it off.

## The lights

| Light | Meaning |
| --- | --- |
| Blue, three blinks | The device has started |
| Blue, a short blink | A frame was received |
| Blue, a flash every two seconds | Bluetooth waits for a host |
| Blue, steady | A host is connected over Bluetooth |
| Red, with the cable in | The board's own charging light |
| Red, a flash every five seconds on the battery | The battery is low |
