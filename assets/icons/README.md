# Icon overrides

The player includes built-in pixel-art icons. Optional external image files can
replace individual icons without recompiling the application.

Use transparent 16x16 PNG files (recommended) or BMP files with these names:

| File name | UI element |
| --- | --- |
| caption_minimize | Player minimize button |
| caption_close | Player and playlist close buttons |
| transport_previous | Previous track |
| transport_play | Play |
| transport_pause | Pause |
| transport_next | Next track |
| toolbar_playlist | Show playlist |
| toolbar_add_track | Add tracks |
| toolbar_artwork | Change album artwork |
| toolbar_info | Track information |
| toolbar_repeat | Repeat |
| toolbar_speaker | Volume |
| toolbar_speaker_muted | Muted volume |

Images are normalised to a 16x16 surface using nearest-neighbour sampling.
Transparent PNG is preferred; BMP is supported but cannot preserve transparency.
Larger source images are accepted, but pixel-art assets should be authored on a
16x16 grid for predictable results.

Lookup order (first valid image wins):

1. %APPDATA%\XP Mini Player\icons\
2. assets\icons\ beside XP Mini Player.exe
3. assets\icons\ in the current working directory

Decoded images are cached until the application restarts. Missing, unreadable,
or unsupported files fall back to the built-in icon, so partial icon packs are safe.
