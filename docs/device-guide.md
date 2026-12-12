# Using the device

How to use a ThinkNode M5 with this firmware by its screen and its two buttons. Everything else is set from the Manage page of the station app.

The pictures are drawn by the firmware's own screen code, with made-up values. `tools/make_screen_pictures.py` makes them, and a host test fails when a screen changes without its picture.

## The controls

| Control | What it does |
| --- | --- |
| Knob on top | Switches the device on and off, and sets how bright the front light is. The light is on for 30 seconds after the start |
| Button ">" | A short press lights the screen for half a minute. Held for a second and a half: Bluetooth on, or off |
| Button "O" | A short press goes to the next screen: the status, the offload and the log screen in LP0 station and LP0 tracker mode, the GNSS screen and the identity screen. Held for a second and a half: the menu. While the Bluetooth code shows, a press puts it away |
| GPS switch on the side | Off lets the GNSS receiver sleep; on wakes it |

In the menu ">" goes to the next line and "O" chooses it. A menu nobody touches closes after half a minute.

## The status screen

![The status screen](screens/status.png)

| Line | Meaning |
| --- | --- |
| Mode | LP1 monitor, LP0 listen, LP0 station or LP0 tracker |
| State | What the device is doing: listening, or a step of an LP0 visit |
| Saved, Heard | Frames kept in flash for a host, and frames received since start |
| GNSS | How the receiver is doing: searching, a fix with its satellites, asleep after a fix, no fix when a search found none, low battery, or switched off |
| Last, RSSI, SNR | The address of the last sender, and how well it came in |
| Batt | The battery voltage, and USB when the cable gives power |
| Time | The time in UTC and where it comes from: gnss, rtc (the clock chip) or host (the app) |
| Below | The station EUI, the firmware version, BT when Bluetooth is on, and RX+TX for a firmware that can transmit |

The screen follows changes about once a minute, and at once when a mode is chosen or the GPS switch is moved.

## The offload screen

A short press on "O" shows the offload screen in place of the status, in LP0 station and LP0 tracker mode. The number that matters is large, so it reads at arm's length.

A tracker shows how many of its messages wait for a station:

![The offload screen of a tracker](screens/offload-tracker.png)

| Line | Meaning |
| --- | --- |
| Large number | Messages in the log that wait to be offloaded. They are kept in flash: switching the device off does not lose them |
| Confirmed | Messages in the log that a station has stored and confirmed |
| Last | How the last visit to a station ended, and how long ago: complete, partial (something is left) or lost |
| Next | When the tracker looks for a station again; "-" when nothing waits |

A station shows how many frames it holds for a host:

![The offload screen of a station](screens/offload-station.png)

| Line | Meaning |
| --- | --- |
| Large number | Frames stored, waiting for a host to take them. Every stored frame was confirmed to its tracker |
| Last | Frames stored in the last visit, and how long ago |
| From | The address of that visit's tracker |
| Ended | Complete, lost, or running while the visit goes on |
| Visits | Visits since the station started |

The screen follows its numbers within a few seconds. The times on it are those of the moment it was drawn: ">" draws it again.

## The log screen

The next screen with "O", after the offload screen, in the same two modes. It shows what is in flash. It is drawn when it is asked for: ">" draws it again.

A tracker shows its own reports. They stay in the log after a station has confirmed them, until the log is erased from the Manage page or the oldest make room:

![The log screen of a tracker](screens/log-tracker.png)

| Line | Meaning |
| --- | --- |
| Large number | Reports in flash |
| Status, Position | How many of them are status reports and how many positions, and behind each number the percentage of them that a station has stored and confirmed |
| Waiting | Reports no station has confirmed yet: the next offload takes these |
| Full, new | How full the log is, and how long ago the newest report was made |

A station shows the frames it stored. It cannot read what is in them; it does know which tracker sent each:

![The log screen of a station](screens/log-station.png)

| Line | Meaning |
| --- | --- |
| Large number | Frames in flash |
| Trackers | From how many different trackers they came; a "+" behind 32 means more |
| Not taken | Frames no host has confirmed to have |
| Full | How full the frame log is |
| Newest | How long ago the newest frame was received |

## The GNSS screen

The next screen with "O", after the log screen.

![The GNSS screen](screens/gnss.png)

The receiver's state, the satellites it uses, how far the position may be off, the position, how old the fix is, and the time. It shows the receiver as it was at the press: ">" draws it again. By default the receiver sleeps for half an hour after a fix to save power; "always on" in the settings keeps it awake.

The state is in plain words: searching, fix, asleep, "no fix found" after a search that ended without one, "low battery", "switched off" or "no receiver".

"Took" is how long the last search that found a fix needed, and whether it was a hot or a cold one. A hot fix follows a recent fix and gets 65 seconds; a cold fix is the first after a start, after more than two hours, or after four hot fixes that failed, and gets 200 seconds. The Manage page sets these times. Cold fixes that keep failing are tried less often, up to once an hour, and on a battery below 3.3 V the receiver sleeps until it is at 3.5 V again.

## The identity screen

Which device this is. It shows for eight seconds at start, after the Smart Parks logo and before the status, and it is the last screen with "O"; one more press goes back to the status.

A tracker is known by its device address, the DevAddr under which its messages arrive in Protect. Below it is the EUI it gives a station:

![The identity screen of a tracker](screens/identity-tracker.png)

In every other mode the device is known by its station EUI, in two halves. Protect knows a station by this EUI, as it knows a gateway:

![The identity screen of a station](screens/identity-station.png)

## The menu

![The menu](screens/menu.png)

Hold "O" to open it. Back, on the last line, returns to the status screen.

### Actions

![Actions for a tracker](screens/actions.png)

What can be done now. For a tracker: "send now" makes a status report, takes a new GNSS fix and looks for a station at once. In the other modes this page holds only Back.

### Settings

![The settings](screens/settings.png)

| Line | Choice |
| --- | --- |
| Mode | Opens the list of modes |
| Bluetooth | On for ten minutes, or off. A station whose Bluetooth is always on shows "always"; choosing it switches Bluetooth off, and the setting with it |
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

Hold ">" until this screen shows. Type the four digits on the Manage page, under Bluetooth. The code is new every time Bluetooth is switched on, and three wrong codes switch it off. A press on "O", or holding ">" again, puts the code away and switches Bluetooth off.

For a station in a remote place the Manage page has two settings, both off at first. With **Bluetooth always on** the station can be reached without a press; a phone may need a few seconds to find it, and holding ">" shows the code; a press on "O" puts it away again, with Bluetooth still on. With **Connect without a code** no code is asked. Then anyone in range can read and change everything, so use it only where nobody else comes.

## The lights

| Light | Meaning |
| --- | --- |
| Blue, three blinks | The device has started |
| Blue, a short blink | A frame was received |
| Blue, a flash every two seconds | Bluetooth waits for a host, in the minutes after a press |
| Blue, steady | A host is connected over Bluetooth |
| Red, with the cable in | The board's own charging light |
| Red, a flash every five seconds on the battery | The battery is low |
