# Console

The **Console** shows every log line from the engine, the renderer and the
editor, and runs commands you type.

It's a tab beside the Content Browser. If you closed it, reopen it with
**View → Console**. Lines logged while the editor was starting are there too.

## Reading a line

Each entry is one line: an icon for its level, the source, the message and, at
the far right, the time it was logged. Warnings and errors have a coloured icon
and message. A message with several lines shows only its first line that is not
empty, ending in `...`; a line too long for the panel ends in `...` too. A
narrow panel leaves out the time and the count.

**Click** an entry to see all of it in a details area below the list: the full
message and the `file:line` in the code that logged it (when known). The text
there can be selected and copied (`Ctrl+C`). Click the entry again, or
**Close**, to put the details away. Hovering a line shows the same in a tooltip.
If the details would cover the entry you clicked, the list scrolls to keep it in
view, which pauses auto-scroll.

The **source** is the part of the program the line came from:

| Source           | What it covers |
| ---------------- | -------------- |
| `ECHELON`        | The engine and the editor: assets, shader compilation, scenes, projects |
| `RAY`            | The renderer |
| `Echelon Editor` | Startup: window, renderer and project loading |
| `Console`        | The commands you type, their replies, and errors from opening or creating a project |

**Right-click** a line for:

| Item             | What it does |
| ---------------- | ------------ |
| Copy line        | Copies that line to the clipboard, with its time, source, level and `file:line` |
| Copy all visible | Copies every line that passes the current filters |
| Only this source | Hides every other source |
| Hide this source | Hides this source |

## Finding what you need

| Control                                | What it does |
| -------------------------------------- | ------------ |
| Trace / Debug / Info / Warn / Error    | Show or hide a level. The number is how many lines it has. Fatal counts as Error. |
| Sources                                | Tick the sources you want to see. A source appears in the list once it has logged something. |
| Search box                             | Shows only lines whose message matches. Separate several terms with commas; `-word` leaves out lines containing *word*. |
| Collapse                               | Merges identical log lines into one row, which stays where the first appeared and shows the latest time, with a `×N` count left of it. Command lines and replies never merge |
| Timestamps                             | Shows the time at the end of each line |
| Auto-scroll                            | Keeps the newest line in view. Scroll up to pause it; scroll back to the bottom to resume. |
| Clear                                  | Empties the panel. The [log files](../getting-started/launching.md#logs) aren't touched. |

The Console keeps the newest 5000 lines. Older ones are only in the log files.

## Warnings and errors you haven't seen

While the Console is behind another tab, its title counts new warnings and
errors: `Console  W2 E1` means two warnings and one error. The counts reset
when you open the tab.

The Console comes to the front by itself only when something **you** started
fails, such as **File → Open Project…**. Errors in the background, such as a
shader that doesn't compile on hot reload, only raise the count.

## Commands

Type a command in the line at the bottom and press `Enter`.

| Command | What it does |
| ------- | ------------ |
| `help` | Lists all commands |
| `help <command>` | Shows how to use one command |
| `clear` | Empties the panel, like the Clear button |
| `log_level` | Shows the lowest level that is recorded |
| `log_level <level>` | Sets the lowest level that is recorded: `trace`, `debug`, `info`, `warn`, `error` or `off` |
| `vsync` | Shows whether VSync is on |
| `vsync on`, `vsync off` | Turns VSync on or off |
| `renderer` | Shows the active renderer (or why none is loaded) and lists the installed ones |
| `stats` | Shows draw calls and the last frame time |

Replies appear in the Console only, not in the terminal or the log files. If
you had hidden the `Console` source, typing a command shows it again.
Typing one also clears the search and scrolls to the end, so the reply is always in
view.

Put an argument that contains spaces in double quotes: `"My Project"`.

- `↑` and `↓` walk through the commands you've typed before.
- `Tab` completes a command name. If several match, it lists them.

The last 100 commands are kept between sessions. On Linux they're stored in
`~/.config/Echelon/console_history` (or `$XDG_CONFIG_HOME/Echelon/`).

## `log_level` or the level buttons?

- The **level buttons** change what is *shown*. Hidden lines are still
  recorded and come back when you turn the level on again.
- **`log_level`** changes what is *recorded*, in the Console, the terminal and
  the log files alike. Lines below that level are lost for good.

To cut noise while you look for something, use the buttons. Replies to commands
aren't log lines, so `log_level` never hides them.
