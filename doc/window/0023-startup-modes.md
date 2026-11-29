# Window Startup Modes

## 1. defterm fallback

When ConDrv starts `corehostw.exe` with a `0x...` server handle and a visible
CONNECT requests a terminal, `defterm_entry` first tries the default terminal
handoff. If no terminal accepts it, `corehostw` hosts the **existing** ConDrv
session in its own real window:

```text
defterm_entry(server)
    -> try_terminal_handoff(...)
    -> (no terminal)
    -> window_connected_entry(server, CONNECT message)
```

The fallback uses the already-pending CONNECT; it does not create a second
console and does not launch a second client.

## 2. COM handoff in corehost's window

`corehostw.exe --window -Embedding` registers the normal `IConsoleHandoff`
class, but on handoff it does not call Windows Terminal. Instead it returns the
ConDrv server and CONNECT message to the window path:

```text
corehostw --window -Embedding
    -> window_com_server_entry()
    -> inbox EstablishHandoff()
    -> window_connected_entry(server, CONNECT)
```

For COM activation, `LocalServer32` must include `--window`:

```text
HKCU\Software\Classes\CLSID\{47A3A1A0-2D3C-4F5E-8B1A-9C3D4E5F6A7B}\LocalServer32
    = C:\1\corehostbinary\corehostw.exe --window
```

## Code separation

- `comserver/com_server.cpp` remains the WT-handoff path.
- `comserver/window_com_server.cpp` is the window-handoff COM path.
- `window/window_connected_entry.cpp` hosts an existing server/CONNECT and has
  no mode checks.
- Window configuration is read from the registry by the launcher; both
  `window_entry` and `window_connected_entry` receive it directly.
- Defterm and COM choose their own entry; the shared window session does not
  branch on defterm/COM.

## Verified

`corehostw.exe --window -Embedding` was registered as `LocalServer32`, a new
`cmd.exe` console was launched, and the `COM_WINDOW_TEST` client appeared in
the corehostw window (not Windows Terminal):

```text
C:\1\com_window_refactored.png
```

The temporary registry changes were restored afterward.