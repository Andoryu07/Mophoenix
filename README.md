<p align="center"><img src="installer/mophoenix.png" width="112" alt=""></p>
<h1 align="center">Mophoenix</h1>
<p align="center">Play mophun games, the <code>.mpn</code> files from early 2000s phones, on your computer.</p>
<p align="center"><a href="https://github.com/Andoryu07/Mophoenix/releases/latest"><b>Download for Windows and Linux</b></a></p>

| | |
| --- | --- |
| ![The game library](docs/library.png) | ![A game with the menu open](docs/play.png) |
| ![Changing the controls](docs/controls.png) | ![The library with a blue backlight](docs/backlight.png) |

mophun was a game platform for phones such as the Sony Ericsson T300, T310 and T610, years before app stores. Mophoenix emulates such a phone: its processor, screen, sound and keys. The program itself looks like one, too: a monochrome display with softkeys, where only the game you pick is in colour.

## Getting started on Windows

1. Download `Mophoenix-Setup-….exe` from the [latest release](https://github.com/Andoryu07/Mophoenix/releases/latest) and run it. It needs Windows 10 or 11 and no administrator rights. The setup is not signed, so Windows may warn about an unknown publisher: choose **More info**, then **Run anyway**.
2. Start Mophoenix. Three small free games are there to try: Star Catcher, Twin Paddles for two players and Treasure Rush for up to eight.
3. Drop your own `.mpn` files into the window. Archives (`.zip`) and phone installers (`.sis`, `.cab`) with games inside work too. Click a game to pick it, and once more to play.

Mophoenix comes without commercial games. Please use games that you own.

## Controls

| Phone | Keyboard | Gamepad |
| --- | --- | --- |
| Joystick | Arrow keys | D-pad or left stick |
| Fire / OK | Enter, Space or Z | A |
| Second fire | X or Ctrl | B |
| Select / menu | C or Shift | X |
| 0–9, *, # | Number keys, number pad, `-` and `=` | shoulder buttons for * and # |

To change them, press F2 or click **Keys**. Click a button on the picture of the phone, then press the key or gamepad button that should work it.

Some phones had a touch screen and a pen: the Sony Ericsson P800 and P900 and the Motorola A920 and A925. With one of these picked under **Menu → Phone model**, the mouse is the pen.

The bar at the bottom always shows which keys do something. In menus, use the arrow keys, the mouse or the number in front of an entry.

| Key | |
| --- | --- |
| F3 | Menu: phone model, speed, backlight, volume and more |
| F2 | Controls |
| F5 / F8 | Save / load state |
| P | Pause |
| Tab (hold) | Fast forward |
| F11 | Full screen |
| F12 | Screenshot |
| Esc | Back to the library |

## Playing together

Games with a Bluetooth or infrared mode work between two copies of Mophoenix, or up to eight if the game is made for more than two players. They connect over the local network, so no Bluetooth adapter is needed.

1. All players start the same game, on computers in the same network or in several Mophoenix windows on one computer.
2. One player lets the game wait for the others. Games call this server, host or similar.
3. The others choose to join in the game, and pick the first one from the list that appears.

- **Windows may ask about the firewall** the first time you wait for a player. Allow it, or the other computer cannot reach you. If the computers do not find each other, check there that Mophoenix may use the kind of network you are in, private or public.
- To play on one computer only, choose **Menu → Play together → This computer only** in the library. Windows does not ask then.
- Mophoenix listens on the network only while a game waits for players. A game for more than two goes on waiting while you play, until eight are together, so that others can join later. Others who search see the name of your computer and of the game. The connection is not encrypted, so use it in networks you trust.
- In a game for more than two, everybody is connected to the player who waited. When that one leaves, the game ends for all.
- Save states and fast forward are off while you play together.

To try it, use Twin Paddles, or Treasure Rush for more than two. Connecting to real phones or over the internet is not possible.

## Online games

Some games fetch or send high scores, or play against others through a server. Mophoenix connects them to the internet as the phones did, but asks you first.

- **You decide.** Before a game connects anywhere, Mophoenix shows where it wants to go. Your answer counts for that server until you leave the game. To switch this off for all games, choose **Menu → Online → Never connect** in the library.
- **The servers of the time are most likely gone**, and their addresses may belong to somebody else today. The game then says that it could not connect, or gets an answer it does not understand.
- **Replacement servers:** if you know a server that does the same job, or run one yourself, open **Menu → Online → Replacement servers** and add a line such as `www.old-server.com = new-server.org:8080`.
- The connections are not encrypted, so do not enter a password that you use elsewhere. Secure addresses (`https`) do not work.

## Text messages

Some games sent text messages (SMS), to challenge a friend or to a paid number of the time. Mophoenix never really sends one, so it cannot cost you anything.

- **When a game sends a message**, you see the number and the text, and choose whether the game should believe that it was sent.
- **To play with a friend**, choose **Menu → Text messages → Copy what the game sent** and give your friend the text in any way you like. Your friend copies it and chooses **Paste** when the game waits for a message, or **Menu → Text messages → Paste one for the game**. Mophoenix looks at what you copied only then, and passes it on only if it is a message for this game.

## When a game does not look or run right

- **Wrong size or missing graphics:** many games were made for one phone. Try another one under **Menu → Phone model**.
- **Too fast or too slow:** change **Menu → Speed limit**.
- **It stops with a message:** please [open an issue](https://github.com/Andoryu07/Mophoenix/issues) with the name of the game and the message. Do not attach the game.

## What works

| | |
| --- | --- |
| 2D games | Yes |
| Encrypted games for Sony Ericsson phones | Yes |
| Sound effects, tones, MIDI and tracker music | Yes |
| Saves and save states | Yes |
| Touch screens | New in 1.0.0. The mouse is the pen. Tried only with a test program so far |
| 3D games | New in 0.2.0. Tried only with a test scene so far, not with real games |
| Packed Symbian and Pocket PC versions (`.mpn`) | New in 0.5.0. Tried only with games packed for testing so far, not with real releases. Some may be encrypted with a key that is not known |
| Installers for Symbian (`.sis`) and Pocket PC (`.cab`) | New in 0.6.0. The game is taken out, nothing in the installer is run. Tried only with installers made for testing so far |
| Installers for Symbian 9 and later, and `.exe` installers | No |
| Two players over Bluetooth or infrared | New in 0.7.0. Between two copies of Mophoenix, see [Playing together](#playing-together). Tried only with our own small game so far, not with real ones |
| Online features (TCP, UDP and web requests) | New in 0.8.0. See [Online games](#online-games). Tried only with test servers so far, not with real games |
| Up to eight players over Bluetooth | New in 0.9.0. How phones did this is not documented, so it is partly a guess. Works with our own small game, real ones may behave differently. If you know a game that uses it, please open an issue |
| Text messages (SMS) | New in 1.0.0. Shown but never sent, see [Text messages](#text-messages). Tried only with a test program so far |

This is a young project that has been tried with few commercial games so far. Reports are welcome.

## When a game does not work

Choose **Menu → Report a problem** while the game runs or after it has stopped. Mophoenix saves a text with details about the game and what went wrong, and the current picture. Then drop both files into a [new issue](https://github.com/Andoryu07/Mophoenix/issues/new). Nothing is sent by itself. Please do not attach the game.

## Where your files are

Games, saves, states, screenshots and reports are in `%APPDATA%\Mophoenix` on Windows and `~/.local/share/mophoenix` on Linux. Uninstalling keeps them. The portable version keeps everything in its own `data` folder.

## Linux

Install the `.deb`, or unpack the `.tar.gz` and run `bin/mophoenix` inside it (it needs SDL2). It looks and works the same as on Windows.

## Building

You need CMake 3.16 and a C++17 compiler. On Windows use Visual Studio 2022; elsewhere install the SDL2 development files.

```
cmake -S . -B build
cmake --build build --config Release
ctest --test-dir build -C Release
```

| Folder | |
| --- | --- |
| `src/core` | The emulator, without any dependencies |
| `src/app` | The interface with its font and icons, the library, the real-time session and the connection between players |
| `src/win`, `src/sdl` | The windows that show the interface on each system |
| `tools` | `mpnrun`, which runs a game without a window; `mpncheck`, see below; the assembler, the free games and the icons |
| `tests` | Tests, which need no game files |

`mpncheck FOLDER --out REPORT` plays every game in a folder by itself for a minute of the game's time, which usually takes a few seconds, and writes a page with pictures that lists crashes, empty screens and missing functions. It only reads your files, and the page stays on your computer.

## Credits

The mophun platform was documented by people who took old phones and SDKs apart. Mophoenix is a new implementation, and it would not exist without what they published:

- [wolphun](https://github.com/klaxons1/wolphun) by klaxons1
- [nofun](https://github.com/RadratSoftworks/nofun) by RadratSoftworks
- [MPN-Specification](https://github.com/modezair/MPN-Specification) by modezair
- [MoRePhun](https://github.com/Luca1991/MoRePhun) by Luca1991

mophun was made by Synergenix Interactive. This project is not affiliated with them or with any phone manufacturer.

## Licence

[GNU General Public License, version 3](LICENSE) or later.
