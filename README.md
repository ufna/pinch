<h1 align="center">
  <img src="data/icons/hicolor/256x256/apps/pinch.png" alt="" width="64" valign="middle" /> pinch
</h1>

<p align="center">
  <strong>Select. Mark up. Paste.</strong><br />
  A small, fast screenshot tool for Linux.<br />
  Grab an area, point at what matters and paste it anywhere.
</p>

<p align="center">
  <a href="#install">Install</a> &nbsp; | &nbsp;
  <a href="#features">Features</a> &nbsp; | &nbsp;
  <a href="#keys">Keys</a><br />
  <sub>X11 and Wayland &nbsp; | &nbsp; Multiple monitors &nbsp; | &nbsp; English and Russian &nbsp; | &nbsp; MIT</sub>
</p>

<p align="center">
  <kbd><img src="https://www.google.com/s2/favicons?domain=gnome.org&amp;sz=64" alt="" width="16" valign="middle" /> GNOME</kbd> &nbsp;
  <kbd><img src="https://www.google.com/s2/favicons?domain=kde.org&amp;sz=64" alt="" width="16" valign="middle" /> KDE Plasma</kbd> &nbsp;
  <kbd><img src="https://www.google.com/s2/favicons?domain=hypr.land&amp;sz=64" alt="" width="16" valign="middle" /> Hyprland</kbd> &nbsp;
  <kbd><img src="https://www.google.com/s2/favicons?domain=swaywm.org&amp;sz=64" alt="" width="16" valign="middle" /> Sway</kbd> &nbsp;
  <kbd><img src="https://www.google.com/s2/favicons?domain=x.org&amp;sz=64" alt="" width="16" valign="middle" /> X11</kbd>
</p>

Pinch captures the screen the moment you press its hotkey. Drag to select an
area and drag again to move it. Add arrows, boxes, numbered steps or a note,
pixelate anything private, then press **Ctrl+C**. Pinch is a small C++/Qt 6
application inspired by Flameshot.

On Wayland pinch captures through the compositor itself: **KWin** on KDE Plasma,
**wlr-screencopy** on Hyprland and Sway. GNOME goes through the desktop portal,
which is also the fallback everywhere else.

<p align="center">
  <img src="docs/assets/readme/hero.webp" alt="pinch overlay: a dashboard selected and annotated with a box, an arrow, a note, numbered steps, a highlighted row and a pixelated e-mail, with the toolbar under the selection" width="1100" />
</p>

## Features

<table>
  <tr>
    <td width="42%" valign="middle">
      <h3>Select in one motion</h3>
      <p>Press the hotkey and drag. A click takes the whole monitor, <b>Ctrl+A</b> takes all of them. Drag inside the selection to move it, or drag its handles to resize it. Press <b>V</b> to return to this mode after drawing.</p>
    </td>
    <td width="58%">
      <a href="docs/assets/readme/select.webp"><img src="docs/assets/readme/select.webp" alt="A terminal window being selected, with the size label and the rest of the screen dimmed" width="640" /></a>
    </td>
  </tr>
  <tr>
    <td valign="middle">
      <h3>Mark it up without hunting for tools</h3>
      <p>Pen, marker, line, arrow, box, ellipse, text and numbered steps are one key away. Hold <b>Shift</b> for straight lines and perfect shapes, press <b>1–5</b> or scroll for thickness, <b>Ctrl+Z</b> to undo.</p>
    </td>
    <td>
      <a href="docs/assets/readme/annotate.webp"><img src="docs/assets/readme/annotate.webp" alt="A failing test in a terminal circled, highlighted and numbered, with a note and an arrow" width="640" /></a>
    </td>
  </tr>
  <tr>
    <td valign="middle">
      <h3>Hide what shouldn't leave your screen</h3>
      <p>Pixelate tokens, e-mails and names with <b>B</b> before you share. pinch has no network code, and saved files are readable only by you.</p>
    </td>
    <td>
      <a href="docs/assets/readme/privacy.webp"><img src="docs/assets/readme/privacy.webp" alt="An API key and the authors column pixelated inside the selection" width="640" /></a>
    </td>
  </tr>
</table>

**Enter** saves the selection as a PNG and copies it with your drawings. **Ctrl+C** copies,
**Ctrl+S** saves, and **Ctrl+Shift+S** asks where. The desktop notification shows the filename,
its folder and an **Open** action. Plasma also shows a preview. After copying, pinch
stays in the background only until something else takes the clipboard.

## Install

### Arch Linux

```bash
yay -S pinch-bin
```

Choose one AUR package from [`pinch-bin`](https://aur.archlinux.org/packages/pinch-bin)
for the prebuilt x86_64 release, [`pinch`](https://aur.archlinux.org/packages/pinch)
to compile the release, or [`pinch-git`](https://aur.archlinux.org/packages/pinch-git)
to compile the current `main` branch.

### Release downloads

Download the Arch or Ubuntu package from [GitHub Releases](https://github.com/ufna/pinch/releases/latest).

```bash
sudo pacman -U pinch-*-x86_64.pkg.tar.zst            # Arch
sudo apt install ./pinch_*_ubuntu24.04_amd64.deb     # Ubuntu 24.04
sudo apt install ./pinch_*_ubuntu26.04_amd64.deb     # Ubuntu 26.04
```

The packages install `/usr/bin/pinch` and the **Pinch** and **Pinch Tray** menu
entries. The release includes `SHA256SUMS` to verify the downloads.

### Build from source

Ubuntu / Debian:

```bash
sudo apt install qt6-base-dev qt6-wayland qt6-tools-dev qt6-l10n-tools libwayland-dev libwayland-bin pkg-config cmake g++
```

Arch:

```bash
sudo pacman -S qt6-base qt6-wayland qt6-tools wayland cmake gcc noto-fonts kstatusnotifieritem
```

Build and install:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build -j
cmake --install build --prefix ~/.local
```

This installs `~/.local/bin/pinch`, the icon and a menu entry. If a newer compiler stops the build on warnings,
add `-DPINCH_WERROR=OFF` to the first command.

### Hotkey

pinch takes a screenshot when it starts, so bind it to a key. The examples use `/usr/bin/pinch` from a package;
after a source install it is `~/.local/bin/pinch`.

- **GNOME:** Settings → Keyboard → Custom Shortcuts. If you already have a custom shortcut,
  `scripts/set-gnome-shortcut.sh /usr/bin/pinch` points the first one at pinch.
- **KDE Plasma** — System Settings → Keyboard → Shortcuts → Add New → Application → pinch. To use
  **Print** or **Meta+Shift+S**, reassign the key if Plasma reports a shortcut conflict with Spectacle.
- **Hyprland:** `bind = SUPER SHIFT, S, exec, /usr/bin/pinch`
- **Sway:** `bindsym $mod+Shift+s exec /usr/bin/pinch`

### System tray

Open **Pinch Tray** from the application menu or run `pinch --tray`. Left-click the tray icon to
capture an area. To open **Settings**, right-click the tray icon or click the gear in the capture
toolbar. **General** controls whether to show the tray icon, which is enabled by default.
**Image Saving** sets the screenshot folder and filename template. **Annotations** sets the color
and line width. **About** shows the current version and links to GitHub.

The default folder is `~/Pictures/Screenshots`. The default filename template is
`Screenshot_<yyyy><MM><dd>_<HH><mm><ss>`, for example
`Screenshot_20261128_142005.png`. Use `<yy>` for a two-digit year, `<hh>` for the 12-hour clock,
or `<#>` for a sequence number. `<###>` pads the number to three digits. If a dated name is already
taken, pinch adds `-1`, `-2`, and so on.

### KDE Plasma 6 overlay animation

Pinch installs the optional **Pinch Overlay** effect. To skip the opening and closing
animations for the Pinch overlay, open **Desktop Effects** in System Settings
(`kcmshell6 kcm_kwin_effects`), enable **Pinch Overlay** and apply. The effect starts disabled.

## Keys

| Key | Action |
|---|---|
| Mouse | Select an area; click = whole monitor |
| Ctrl+A | Select all monitors |
| P M L A R E T N B | Pen, marker, line, arrow, rectangle, ellipse, text, number, pixelate |
| V | Return to the default move mode (drag outside the selection to start a new one) |
| Shift while drawing | 45° lines, squares and circles |
| 1 – 5 | Line width presets; mouse wheel changes it by 1 |
| Ctrl+Z / Ctrl+Shift+Z | Undo / redo |
| Enter | Save to the screenshot folder and copy to clipboard |
| Ctrl+C | Copy to clipboard |
| Ctrl+S | Save to the screenshot folder |
| Ctrl+Shift+S | Save as… |
| Esc | Finish text / close |

Hotkeys work in any keyboard layout. The interface follows the system language (English or Russian).

## Development

Run `ctest --test-dir build --output-on-failure` after building. The
[Build and test workflow](.github/workflows/build.yml) runs the test suite and builds packages
for Arch Linux, Ubuntu 24.04 and Ubuntu 26.04 on pull requests and pushes to `main`.

The manually dispatched [Release workflow](.github/workflows/release.yml) uses the version in
`CMakeLists.txt`. It builds and tests the packages, verifies the release downloads and publishes
them on GitHub. It can then update the three [AUR packages](packaging/aur/README.md).

## Notes

- **KDE:** run the installed `pinch` (from a package or `cmake --install`); otherwise screenshots go through the slower portal.
- **GNOME Wayland:** pinch has no window when it captures, so GNOME can't ask for screenshot permission. Grant it once
  with `allow-gnome-screenshots.sh` (`scripts/` in the source, `/usr/share/pinch/` in packages; `set-gnome-shortcut.sh` runs it too).
- If capturing fails, pinch shows the reason. You can force a method:
  `PINCH_CAPTURE=x11|screencopy|kwin|portal pinch`.
- Pixelation averages blocks of 12 px or more, but text in a known font can sometimes be recovered from it.
  Don't rely on it for passwords.

[MIT](LICENSE)

<sub>Screenshots show the real pinch overlay over a synthetic desktop.</sub>
