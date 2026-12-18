# The F8 console

VI:MP has a console in the game, like FiveM's. Press **F8** to open it and F8 or Esc to close it. While it is open,
the game gets no keys, and the console uses the mouse while it has the foreground. `console_key` (the launcher's Settings, Keys, or F2) picks another key; `console=0` turns it off.

F8 is also VODKA's vehicle camera under larp. The console hides its key from the game layer, so F8 only opens the
console.

## What it shows

F8 shows typed commands and their responses by default. **Debug → Show client log** adds the
recent `vimp.log` stream, including raw warnings and browser errors. This is a view only:
`vimp.log` is written in full whether the option is on or off. PgUp and PgDn scroll; Ctrl+L
clears the F8 history, not the file.

## Toolbar

Click a menu above the log, or press **Ctrl+M** and use the arrow keys and **Enter**. **Esc** closes the menu
before it closes the console. Typing another key returns to the command prompt.

| Menu | Actions |
|---|---|
| **Quit** | **Quit game…** opens a confirmation with **Cancel** selected by default. |
| **Debug** | Open NUI DevTools, toggle the debug overlay or prompt logging, or show the client log. |
| **Tools** | Toggle the resource monitor, open the local log in the Windows text editor, record a native NUI performance trace, clear the console or list commands. |
| **Overlays** | Toggle the FPS counter, the performance strip, the performance graphs or the network graphs, or check network latency. |

Menu actions use the same local dispatcher as typed commands. A server that restricts NUI DevTools or server-side
resource metrics still enforces those permissions. The toolbar does not add a remote debugger, a new launch
system, or FiveM's arbitrary developer-menu registration API.

For an in-game check, test keyboard and mouse at 100% and 150% display scaling in a window and in borderless mode;
try pressing the mouse in one row and releasing in another, Alt+Tab during a click, and Cancel in the quit menu.
Verify that clicking does not turn the camera or fire, that game input returns once F8 closes, and that a server
which denies DevTools denies the menu action too.

## Commands

Type `help` for the list and `help <command>` for one. Tab completes a command; Up and Down bring back the lines you
typed.

| Command | What it does |
|---|---|
| `help [command]` | the commands and how to use them |
| `clear` | empties the console |
| `console_log [0 \| 1 \| toggle]` | reports or changes whether F8 shows the raw client log; does not affect the file |
| `open_log` | opens the local client log as text |
| `resmon [0 \| 1]` | shows or hides what each resource takes (see below) |
| `nui_devtools` | opens the active Chromium backend's DevTools for resource pages (NUI). On a server with `setr vimp_nui_devtools off`, only for a player its access lists allow `vimp.nui_devtools` |
| `nui_profile` | starts or stops a 15-second native NUI timing trace, saved locally to `%LOCALAPPDATA%\ViMP\nui-traces`; unavailable when the server disables NUI diagnostics |
| `settings` | the settings you can change here, with their values |
| `cmdlist` | every command: the console's, the chat's, the client resources' and the server's |
| `say <text>` | a chat line; `say /kick 3` is a server command |
| `quit` | closes the game |

**Settings.** `debug`, `prompt_debug`, `fps`, `cl_drawperf`, `perfgraph`, `netgraph`, `tag_range`, `ui_scale`. The name
alone says the value, and turns an on/off one over (`debug` turns debug mode on or off). With a value it sets it:
`tag_range 80`. A change lasts until the game closes; vimp.ini keeps the value for the next time.

**Test commands.** `ents`, `mark <text>`, `clearworld [peds | cars]`, `tasks`, `scripts [kill <name>]`, `controls`.
They need debug on (`debug 1`). Until 0.3.0-beta.5 they were chat commands with `/`; the chat now says where they
went.

**The rest.** The chat's own commands (`players`, `id`, `pos`, `tp`, `time`, `kill`, `ping`) work here without the
slash. So do the commands the server's client scripts register (`RegisterCommand`). Anything else goes to the server
as `/<line>`, as if typed in the chat.

## Performance and network overlays

As FiveM's. Each is off until you turn it on from F8 (its name, or the Overlays menu), stays with the console closed,
and is off again the next time the game starts.

- `cl_drawperf`: a strip in the top left corner with FPS, ping, packet loss, CPU, GPU, GPU temperature and video
  memory. It hides while the console is open over it.
- `perfgraph`: the last minute of FPS, CPU, GPU, GPU temperature and video memory.
- `netgraph`: the last minute of ping, jitter, packet loss, and what comes in and goes out (KB and packets a second,
  voice included).

Where the numbers come from:

- **Ping** is the best of the last answers, as an answer waits for the game's next frame before it is read.
- **Packet loss** is of the round trip: the share of the pings of the last 20 seconds that got no answer within 2
  seconds. While the strip or `netgraph` is on, the client pings five times a second instead of once. It shows `-`
  for the first seconds and while you are not in a server.
- **CPU and GPU** are Windows' own counters, as in the Task Manager: the whole processor, and the busiest engine of
  the graphics card the game draws on, for all programs. Video memory is also what all programs use on that card.
- **GPU temperature** is what the display driver tells Windows. A `-` means that the driver does not give it.

They are read twice a second on a thread of their own, only while an overlay is on.

## resmon

`resmon` shows a panel on the right, also with the console closed:

- **This game:** each client resource, the milliseconds its Lua takes per frame (average over the last second), its
  longest call in that second, and the memory of its Lua state.
- **Server:** the same per server resource, in milliseconds per second. The server only answers players its access
  lists allow `command.resmon` (`add_ace group.admin command allow` covers it); for others the panel says it is for
  admins. An older server does not answer.

A call from one resource into another (an export, an event) counts for both: the caller waited for it.

The server's own console has `resmon` too.
