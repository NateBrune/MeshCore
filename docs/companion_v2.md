# MeshCore 2.0 style companion for the RAK4631 and Heltec T114

`RAK_4631_companion_v2` is a BLE companion build for a RAK4631 with a 128 x 64 OLED, a GPS
(RAK12500 or RAK12501) and the RAK1904 accelerometer, made to be used without a phone.
It speaks the same protocol as `RAK_4631_companion_radio_ble`: the MeshCore apps, CLI settings,
contacts and channels all stay as they are, and either build can be flashed over the other.

`Heltec_t114_companion_v2` is the same for a Heltec T114 with its display, over
`Heltec_t114_companion_radio_ble`. It has no accelerometer, so it is all the button: a press
is two taps, holding it three taps, two presses go back. The GPS is the optional module; without
one the map is around the node's position as set in the app. The map files are the same for
both boards and go in the same place.

## Inputs

The button and taps on the case mean the same thing everywhere:

| Word | Button | Case | What it does |
|------|--------|------|--------------|
| NEXT | press | double tap | next page, item, older message or reply |
| ACT  | long press | triple tap | open, choose or send |
| BACK | double press | (wait) | back; every screen also goes back by itself after 30 s |

Every 2.0 screen has a bar at the bottom that says what two taps (`••`) and three taps (`•••`) do
there. While taps are being counted, dots in the top right corner show how many were felt.

On the map and radar pages the inputs work as before (triple tap cycles the zoom levels).

## Screens

- **Home**: clock and date, battery, GPS and Bluetooth, nodes heard today, unread messages and the
  closest favorite with its distance and direction. ACT opens the action ring.
- **Hello**: the first time, three short steps teach the two taps by doing them (a wrong tap shakes
  the screen, like a wrong password). It's saved as `hello` in the UI prefs.
- **Action ring**: Inbox, SOS, Tools and Settings. NEXT moves around it, ACT chooses. Sending an
  advert is the Advert page, two taps along from home; the radar is the Compass, in Tools.
- **Settings**: in three groups, as the Tools are. Three taps open a group and change a setting;
  Back goes up to Settings, on the group you came from.
  - *Display*: when the screen turns off, km or miles, and the unread LED (on by default: while
    messages are unread and the screen is off, an LED flashes for 40 ms every 4 s. The green one on
    the RAK4631, the only one on the T114, which also lights while sending; `unread_led` in the UI prefs).
  - *Time*: a 24 or 12 hour clock, and the time zone.
  - *Idle*: when idle (Off: the screen turns off; Wake up: and lights up for packets, messages,
    pings and traces; Saver: a screensaver instead), and which screensaver (the Show, Radar, Node
    tour, Live map, Names, Clock, Status, Live radar; Live map only with a map installed).
  The time zone is the one set from the app, or Auto: from the GPS position, its longitude with
  Europe's own zones and summer time as in North America and Europe. Close for most places, not
  all; three taps go through every zone and back to Auto.
  Two screensavers are dark most of the time: Status lights up for 12 s every minute, Live only
  when a packet comes. A tap on them while dark goes straight back to where you were.
- **Low battery**: on battery, the screen lights up for a few seconds with "Battery 15%", and
  later "Battery low 5%". Each comes once, and again only after the battery was charged above it
  (by 5 %, read on battery). Not in the first minute after it is turned on, while the reading settles.
- **Inbox**: conversations with people and channels, newest first, then your favourite contacts
  (starred in the app) and every channel that is set up but quiet so far, so you can write to
  them first. A bar marks an SOS.
- **Conversation**: a feed with the newest message at the bottom. NEXT scrolls to older messages,
  and after the oldest back to the newest; the bar shows where you are (`3/12`). Ours are on the
  right with how they did, as the apps say it: *sent* (nothing heard of it since), *repeated* or
  *repeated 3x* (repeaters were heard passing it on: more is better, and in a channel it's the only
  sign it went out), *delivered* (a direct message they acknowledged), *not delivered*. What you
  send from the app shows here too. A position in a message ("39.95810,-75.15990")
  gets a line with its distance and an arrow, or the compass direction when there's no heading.
  A message that arrives opens its conversation, after its way across the map if the map is on;
  if you are reading further up, it doesn't move what you are reading. Then NEXT closes it, ACT
  replies, and untouched it goes away by itself after 30 seconds; it stays in the inbox.
- **Quick replies** end with **Back**. Untouched for 10 seconds they go back to the conversation too.
- **Conversation ring** (ACT in a conversation): Reply (the quick replies), OK, Done and +Pos
  (your position as text). For a contact that is on the map or radar, OK becomes Find, which
  opens it there. All of this works in channels too.
- **Sending**: after choosing what to send there are 2.5 seconds to take it back with NEXT or BACK.
  ACT sends it at once. A chirp means it was delivered.
- **SOS**: five seconds to cancel with any input, then a message with your position goes to every
  favorite contact (or the first channel if there are none) every two minutes until stopped
  with ACT. The home page shows a banner while it is on. An SOS that arrives from someone else
  always turns the screen on and sounds, even while the app is connected.

Messages sent from the node aren't in the app's history, because the app keeps its own.

## Tools

From the action ring, in three groups and Battery, so each one has one place:

- **Radio**: Nearby, Trace, Scope, Sniffer, Link
- **Find**: Fox hunt, Range test, Spot, Compass
- **Views**: Status, Live map, Live radar, Radar, Radar clock, Radar names, Show, Node tour, Light
- **Battery**

The views run until any tap or press. Compass is the
radar you pick a node in and that points the way; two taps all the way out go back.

In every tool two taps do the tool's thing and three taps go back; the bottom
line says what exactly. Tools that are being watched keep the screen on.

| Tool | What it shows | Two taps |
|------|---------------|----------|
| Nearby | the repeaters heard directly, the best first: signal bars, SNR, when last heard. Three taps on one traces to it | next one |
| Trace | a trace to a repeater and back: each hop as a dot, how every link heard it going out (above) and coming back (below), the round trip time | again |
| Scope | the level on the channel as it goes, with the noise floor and a mark for each packet | 6 s, 30 s or 2 min wide |
| Sniffer | every packet heard: kind, hops, age, SNR and bars; packets a minute and how busy the channel is | list or a minute of stats |
| Fox hunt | a big meter of how loud they are, warmer or colder, and the best so far. For a repeater it's pinged every 15 s; for others it's what they send or pass on | ping now, or start over |
| Range test | pings a repeater every 15 s: how many came back, SNR, and the farthest from the start that answered | pause, go on |
| Spot | mark where you are, then an arrow and the distance back to it | move the spot here (asks first) |
| Link | the radio settings, the link budget with ranges near the ground, airtime | next page |
| Battery | charge, volts, how fast it's going (a line through the last half hour), how long it will last or until it's full, and where the power comes from: USB, or solar when it rises with nothing plugged in. Then graphs of the last 30 minutes and the last day, and the last 4 charges with how fast they went. It doesn't keep the screen on, which would skew it | next page |
| Light | the whole screen lit | dimmer |
| Show | the idle show; a packet halts it to show where it went | |
| Status | rows as on a tool: time and date, battery (volts, how long it lasts or until full), new messages and from whom, nodes heard today and in the last hour, the closest node with distance and direction, the noise floor and SNR of the last packet, GPS satellites or the position. As a screensaver it lights up for 12 s a minute | |
| Live map, Live radar | each packet's way, zoomed in so all of it shows, hop by hop, twice, with what it was and how many hops. Live map is on the map where there is one. Opened here, it replays the packets of the last half hour when it's quiet, marked *Replay* and how long ago; as a screensaver it stays dark until a packet comes | |
| Radar | the radar on a square, the beam stopping on each node for 3.5 s with a ring around it: name, distance, direction and when it was heard | |
| Radar clock | the radar, with the time, the date and how many nodes, and how many were heard in the last hour | |
| Radar names | zoomed in on the closest five, numbered on the radar and listed beside it with how far; the one the beam just passed is lit | |
| Node tour | one node after another, 15 s each, with name, distance and direction | |
| Compass | pick a node on the radar, then a compass to it | zoom out, then back |

Pings are trace packets, like the app's ping: there and back along the known way to a repeater,
or straight to it.

## Typing

Quick replies start with **Type...**: a keyboard you use with taps alone, the way switch users
type. A highlight goes over the rows by itself, then over the keys of the row picked; three taps
pick, two taps move on sooner. While taps are being counted the highlight holds still, so what's
picked is what was lit when tapping started. Letters come in order of use, words to finish the one
being typed come first once there are some, including words from the conversation (names,
places). Capitals and the space after punctuation come by themselves. The last row has delete,
send and quit. Twice round with nothing typed and it goes back to the quick replies; untouched
for 45 seconds with something typed, it goes back to the conversation and keeps what was typed for
the next time you type to them. Quit throws it away.

The quick replies are the device's own: the MeshCore apps keep theirs on the phone. After Type...
come the last few short things you sent, from here or from the app, so a reply you use from the
phone is on the wheel once you've sent it.

The inbox and the learned replies are kept in flash, written at most every 10 minutes and when the
node is turned off, so they are still there after a restart or an update.

## Map

The map also shows where you've walked (solid, then dashed further back), each range test ping
where it happened (a dot, bigger the better it was heard, or a cross if it wasn't), and the marked
spot as a pin. A range test walk makes a coverage map. These are only in the 2.0 build.

## Motion

Screens move like they mean something, at about 30 frames a second:

- Going deeper (inbox, a conversation, the quick replies) pushes the new screen in from the right,
  while the old one drifts a third as far and dims. Going back is the same the other way.
- Rings open in a circle from the middle and grow into place; they close the same way.
- The pages of the home screen that are drawn on the canvas (home, map, radar) slide side by side.
- A new message comes up from the bottom; in an open conversation it rises into the feed.
- The inbox highlight glides from row to row and the list scrolls by the pixel; the quick replies
  turn like a wheel; the pointer of a ring swings around it and the choice grows into its highlight.
- Scrolling a conversation moves it down by exactly one message; past the oldest it sweeps back to
  the newest.
- The SOS countdown empties a ring, alerts grow out of a pill at the top.

All of it settles like a spring without bouncing (0.2 to 0.4 s). Taps are still counted while
it moves, and a tap in the middle of a motion starts the next one from where things are.

## Sensors

To make room, this build only has the drivers of sensors that fit in a case with this hardware:
GPS, RAK1901 (SHTC3), RAK1902 (LPS22HB) and RAK1906 (BME680, without BSEC). Use
`RAK_4631_companion_radio_ble` for other sensors.
