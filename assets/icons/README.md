# Editable icon artwork

Every player icon is a separate **16 x 16 transparent PNG** in this folder.
The application no longer contains vector or pixel-art fallback drawings:
these PNGs are the source of truth for all visible icons.

Open a PNG in Paint.NET, GIMP, Aseprite, Krita, or another pixel editor, draw
on its 16 x 16 canvas, save it, and restart the player. Keep the transparent
background. BMP is also accepted, but cannot preserve transparency.

| File | Used for |
| --- | --- |
| `caption_minimize.png` | Minimize player |
| `caption_close.png` | Close player and playlist |
| `transport_previous.png` | Previous track |
| `transport_play.png` | Play |
| `transport_pause.png` | Pause |
| `transport_next.png` | Next track |
| `toolbar_playlist.png` | Show playlist |
| `toolbar_add_track.png` | Add tracks |
| `toolbar_artwork.png` | Change artwork |
| `toolbar_info.png` | Track information |
| `toolbar_repeat.png` | Repeat playlist |
| `toolbar_speaker.png` | Sound on |
| `toolbar_speaker_muted.png` | Muted |
| `menu_check.png` | Checked menu item / selected toolbar marker |

The previous and next images are separate mirrored assets. Edit either one
without recompiling. Keep both at 16 x 16 for matching visual weight.

Lookup order (first existing valid image wins):

1. `%APPDATA%\\XP Mini Player\\icons\\`
2. `assets\\icons\\` beside `XP Mini Player.exe`
3. `assets\\icons\\` in the current working directory

For quick customisation, copy the folder beside the EXE and overwrite PNGs.
No source-code edits or rebuild are needed. Images are cached until the player
restarts. If an icon is missing, its button is left blank rather than drawing a
second, hard-coded icon.
