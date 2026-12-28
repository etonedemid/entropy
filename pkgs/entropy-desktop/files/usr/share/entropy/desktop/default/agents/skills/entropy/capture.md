# Capture and Sharing

Read this before taking screenshots or screen recordings, extracting text from
the screen, or sharing files with other machines.

## Screenshots

```bash
entropy screenshot                            # Interactive smart-region flow
entropy capture screenshot region             # Select a region
entropy capture screenshot windows            # Pick a window
entropy capture screenshot fullscreen save    # Full screen, straight to disk
```

The first argument picks the screenshot mode (`smart|region|windows|fullscreen`). A capture saves to `~/Pictures/Screenshots` (override with `ENTROPY_SCREENSHOT_DIR`), copies to the clipboard, and shows a notification with the shot's thumbnail and an Open button. A second argument of `copy` or `save` does only that one.

## Screen Recording

```bash
entropy screenrecord --fullscreen             # Start recording the full screen
# ...exercise whatever you want on film...
entropy screenrecord --stop-recording         # Stop; prints the saved path
```

Optional flags: `--with-desktop-audio`, `--with-microphone-audio`,
`--with-webcam` (plus `--webcam-device=` and `--webcam-size=`), and
`--resolution=<size>`. Without `--fullscreen` a region picker opens first.
Recordings land in the configured Videos directory (override with
`ENTROPY_SCREENRECORD_DIR`). Resize a live webcam overlay with
`entropy capture webcam resize <smaller|larger|reset|small|medium|large>`.

If recording fails to start, rerun with `ENTROPY_SCREENRECORD_DEBUG=true` to
collect a log at `$XDG_RUNTIME_DIR/entropy-screenrecord.log` (or `${XDG_STATE_HOME:-$HOME/.local/state}/entropy/entropy-screenrecord.log` without a session runtime directory) worth attaching to a bug
report.

## Text Capture (OCR)

```bash
entropy capture text    # Select a region; extracted text goes to the clipboard
entropy capture qr      # Select a QR code; its contents go to the clipboard
```

## Sharing Files

```bash
entropy share clipboard               # Share the clipboard via LocalSend
entropy share file <path...>          # Share files with nearby devices
entropy share folder <path>           # Share a folder

entropy tailscale send <machine> [file...]    # Taildrop to a tailnet machine (picker without files)
entropy tailscale receive [--once] [directory]  # Save incoming Taildrop files
```

Shrink large captures before sharing them:

```bash
entropy transcode [input] [format] [resolution]   # Re-encode pictures/videos for sharing (picker without input)
```
