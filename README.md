<h1 align="center">Couch</h1>

<p align="center">
  <b>Turn your Omarchy PC into a TV box.</b><br>
  Stream, play, watch films, and browse your files from the sofa,<br>
  with your TV remote, an air mouse, or a controller.
</p>

<p align="center">
  <b><a href="#install">Install</a></b> ·
  <a href="#what-it-fixes">What it fixes</a> ·
  <a href="#what-you-can-do">What you can do</a> ·
  <a href="#privacy-and-network-connections">Privacy</a>
</p>

![Moving from partially watched films to Films, TV series, apps, and Steam games](docs/media/home.gif)

Couch is a home screen made for the TV. Everything is big, readable from
across the room, and reachable with a few buttons. Pick an app and it opens
full screen.

## What it fixes

| The problem | With Couch |
| --- | --- |
| **The desktop is made for a desk**, with small text and a keyboard. | Couch is made for the TV: big tiles, and a remote, an air mouse, or a controller. |
| **Netflix and Prime Video look worse on Linux**: browsers there get no 4K or HDR. | Put your TV's own apps on the home, and open them in full quality from Couch. |
| **You are stuck in an app** without a keyboard. | Press Home on the remote, or hold Select + Start on a controller: a panel opens over the app, with the home one step away. |
| **Outside Steam, a controller does nothing on the desktop.** | It becomes a mouse, and a keyboard appears on screen, in any app. |
| **Streaming, games, and files live in separate programs.** | They are all on one home screen. |
| **Your own films and series need yet another app.** | Connect Jellyfin or Kodi, and they are on the home too, next to Netflix and your games. |
| **Switching between a gaming mode and the desktop** is a hassle, and the gaming session can freeze. | Couch runs on your normal desktop. No separate gaming session. |
| **Nothing on the PC understands "find the Dune trailer".** | Connect an AI model, and ask in your own language: it finds things, answers, and changes settings for you. |

## What you can do

### Your films and series, on the home

Connect Jellyfin or Kodi, and your films and series are on the home, with what
you left halfway ready to resume. Browse by genre, read what a film is about,
and pick a season and an episode. Jellyfin needs no app of its own, and if you
use both, they share one library.

![Browsing films by genre, then the seasons and episodes of a series](docs/media/library.gif)

### Find anything

One search covers your films, series, games, and apps. Type a name, or pick a
genre when you don't know what to watch. Or just ask: "play the film Dune",
"resume Breaking Bad".

![Searching the library by name and by genre](docs/media/search.gif)

### Open an app and come back home

Netflix, YouTube, Steam, or any app opens full screen. Go home when you like:
the app stays open, ready to resume, and what was playing pauses in the apps
that allow it, such as browsers, mpv, and Kodi.

![Opening Skyline full screen and returning home from the panel while Skyline stays open](docs/media/launch.gif)

### Plug in a drive and watch

Plug in a USB stick or an external disk, and it shows up on the home, ready to
open. Couch's own file browser is made for the TV: big previews of photos,
videos, and music, moved through with a remote or a controller. When you are
done, remove the drive safely from the same place.

![A USB stick is plugged in, shows up on the home, and its photos open full screen](docs/media/files.gif)

### Use any app from the sofa

Point with an air mouse, or turn the controller into a mouse. A keyboard
appears on screen when you need to type, with `https://`, `.com`, and the like
one press away. Even apps that were never made for a TV work from the sofa.

![Using a controller to point, scroll, and type on Wikipedia](docs/media/control.gif)

### Make the home your own

Add websites and apps, and arrange them in rows. Your Steam games appear by
themselves. You can install new apps from Couch too: it works in the
background, and asks for your password on screen when it needs it.

![Adding DAZN to the home from the Web tab](docs/media/add.gif)

### Just say it

Press the remote's microphone button and say "open Netflix", "pause", or
"volume down". Speech is understood on your PC, unless you choose a cloud
service. These quick commands work with no AI at all, in all 50 of Couch's
languages. When a name fits several things ("open YouTube" with YouTube TV
there too), Couch shows them and asks which one. The phrases are in
[src/voice-commands.txt](src/voice-commands.txt): corrections from people who
speak the language are welcome.

![Voice commands lower the volume and find adventure films and series](docs/media/voice.gif)

### An assistant that runs your TV

Connect an AI model, on your own PC with Ollama or online with Claude or any
OpenAI-compatible service, and talk to Couch in your own language:

- *"Find the Dune trailer"* opens it on YouTube.
- *"Who directed this film?"* searches the web, and answers aloud.
- *"Show me films like Interstellar"* shows a page of posters, each one a link.
- *"Make everything bigger, I can't read it from here"*, *"connect my
  headphones"*, *"turn the TV off"*: it changes any setting of Couch, the PC,
  and the TV for you.
- *"What's on screen?"* looks at the app in front, if you let it.

The model sees only what you allow, as [Privacy](#privacy-and-network-connections)
lists.

### Built for Omarchy

Couch looks and works like the rest of your Omarchy desktop. It takes your
theme's colors, font, and corners, and your wallpaper, and changes with them.
It speaks all 50 of Omarchy's languages. Sound, Wi-Fi, Bluetooth, updates,
installing apps, the weather, and the screensaver all go through Omarchy's own
commands, so they behave the same as on the desktop. Couch gives Hyprland its
rules while it runs, and takes them back when it quits.

![Couch changes colors and wallpaper from Tokyo Night to Catppuccin Latte to Everforest](docs/media/theme.gif)

### The best picture: your TV's own apps

Streaming sites on Linux play below the quality you pay for. Pair your TV
(Samsung, LG, Google TV, Android TV, or Roku) and put its Netflix, Prime
Video, or Disney+ on the home: Couch switches the TV to them, in the best
quality the TV has, up to 4K and HDR, next to everything on the PC. The PC's
remote keeps working there: arrows, OK, Back, volume, and channels go to the TV,
and Home brings you back.

> **Tested only with a Samsung TV so far.** The other brands use their own
> remote protocols, but nobody has tried them on a real TV yet: some things may
> work differently, or not at all. If you have one, please
> [say how it went](https://github.com/Vally11Byte/couch-for-omarchy/issues).

### And also

- **Play games from another PC** with Moonlight.
- **Turn everything off with one key:** the remote's power key pauses the film
  and puts the PC to sleep, and the TV goes off with it. When the PC wakes, so
  does the TV.
- **Use the TV's own remote for Couch**, with a USB HDMI-CEC adapter.
- **Manage the PC from the sofa:** sound, Wi-Fi, Bluetooth, updates, and power.
- **Hear what you press:** short, quiet sounds in three styles, wood, kalimba, or
  neon, or none at all.
- **Fit any TV:** change the size of everything, and fix a picture that is cut
  off at the edges.

## Install

You need a PC running [Omarchy](https://omarchy.org). Open a terminal and run:

```sh
git clone https://github.com/Vally11Byte/couch-for-omarchy ~/.local/share/couch-for-omarchy
~/.local/share/couch-for-omarchy/bin/install
```

Then open **Couch** from the app launcher. A short setup helps you get
started. Press **Start** on the controller, or **?** on a keyboard, for help
at any time.

**Strongly recommended on a PC that lives by the TV: turn off the password.**
Otherwise Omarchy asks for it at startup and after every sleep, and you have
to get up and find a keyboard. In the Omarchy menu, open **Setup › Security ›
Passwordless Login**, or run:

```sh
omarchy setup security passwordless login always
```

Anyone who has the PC in their hands can then use it and read its files, even
though the disk is encrypted, so don't do this on a laptop you carry around.
It is Omarchy's own setting, and it only works when the disk is encrypted. To
ask for the password again, run it with `--disable` instead of `always`.

The installer builds the latest release. It may ask for your password, to add
missing packages and to let Couch use mouse mode. Couch tells you when a new
release is out, and installs it when you say so.

### Uninstall

In Couch, open **Settings › Uninstall**, or quit Couch and run:

```sh
~/.local/share/couch-for-omarchy/bin/uninstall
```

You choose whether your settings and sign-ins go too. The packages Couch
needed stay, since other apps may use them.

## Privacy and network connections

Couch sends no telemetry. Besides the sites and apps you open, this is
everything it connects to.

**On its own**

- **GitHub** (api.github.com), for new versions and their notes: a minute
  after Couch starts, every six hours, and when Settings opens; `git fetch`
  when you update.
- **wttr.in**, for the weather, every half hour, through Omarchy's weather
  commands.
- **Mozilla**, to download uBlock Origin for Couch's Firefox profiles. Firefox
  itself downloads Widevine, which streaming services need.
- **Icons for web tiles**, looked up the way Omarchy's web apps do: Homarr
  Dashboard Icons on jsDelivr, then the website itself, then Google's favicon
  service, which receives the site's address.
- **Your system's update sources**, through Omarchy's
  `omarchy-update-available`.

**Only when you use the feature**

- **Arch's and Omarchy's package mirrors**, through pacman, when you install
  an app from Couch.
- **Voxtype's or Superwhisper's downloads**, through Omarchy's installers, when
  you set up voice.
- **Superwhisper's cloud**, which receives what you say, only if you pick it
  instead of recognition on your PC.
- **Hugging Face and PyPI**, for the list of reading voices and their samples,
  and to download Piper and a voice when you set it up.
- **Jellyfin or Kodi**, for Continue watching and your films and series.
  They also receive what you mark as watched, and Jellyfin how far you watched.
- **Your TV**, on your local network. Looking for one sends an SSDP search and
  tries each local address at the TV ports below. Once paired, Couch uses the
  brand's own remote protocol (Samsung 8001/8002, LG 3000/3001, Android TV
  6466/6467, Roku 8060), and Wake-on-LAN on UDP 9.

**Only if you add an AI model**

- **The model you add** receives what you say that is not a command, the last
  few exchanges, Couch's instructions, the pages of Couch's own guide and
  settings it asks to read, and what it looked up.
  - It also receives what is open, playing, and installed, and the names of
    your apps and devices, unless you turn that off.
  - It receives a picture of the window in front, when it asks, only if you
    turn that on.
- **Your SearXNG**, if you give its address, receives what the model searches
  for, pictures included. Couch then opens the result pages the model reads.
- **wttr.in** receives the city when the model checks the weather.
- **The sites the pictures come from**, when the model shows a page with them.

## Requirements

Couch runs on Omarchy with Hyprland's Lua configuration. The installer adds Qt
6 and the build tools if they are missing. The rest depends on what you use:

| For | You need |
| --- | --- |
| Websites and streaming | Firefox or Chromium |
| Videos and music | mpv, and mpv-mpris to pause it (the installer adds it) |
| Typing into other apps | wtype |
| Wi-Fi | NetworkManager |
| Previews of open apps, and letting an AI model see the screen | grim |
| Voice | PipeWire, with Voxtype or Superwhisper |
| Answers read aloud | uv, to install Piper |
| HDMI-CEC | A USB adapter, and libcec, which Couch installs from its TV settings |
| Pairing a Google TV | openssl |

## Building and tests

Couch is written in C++17 and Qt 6 Quick, and built with CMake.

```sh
bin/build    # builds build/couch
bin/test     # runs the tests offscreen
```

[AGENTS.md](AGENTS.md) has the project's conventions. `tools/i18n-sync` lists
missing translations, and `tools/record-demos` records the GIFs on this page.

Users only receive releases, never `main`. To publish one, raise the version
in `CMakeLists.txt`, then tag it and make a GitHub release; Couch shows its
notes to its users.

```sh
git tag vX.Y.Z && git push origin vX.Y.Z
gh release create vX.Y.Z --title "X.Y.Z" --notes-file notes.md
```

## License

[MIT](LICENSE). The theme and translation code (`src/theme.*` and
`src/translator.*`) follows Omacut and Monologue, by David Heinemeier Hansson,
also under the MIT License.
