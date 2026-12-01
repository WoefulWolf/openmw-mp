OpenMW Multiplayer
==================

A fork of OpenMW that adds multiplayer while changing as little of the engine as possible. Most engine changes are small hooks that the server and client plug into, and every one of them is listed in [PATCHES.md](https://github.com/WoefulWolf/openmw-mp/tree/multiplayer/docs/multiplayer/PATCHES.md).

Keeping those changes small is what lets the fork follow upstream releases. The current base is [openmw-52](https://github.com/OpenMW/openmw/tree/openmw-52).

## What it is

The server is OpenMW running headless. It is authoritative. Clients send what the player is trying to do, and the server checks it and decides the outcome. Networking uses Valve's [GameNetworkingSockets](https://github.com/ValveSoftware/GameNetworkingSockets).

Because the server owns the game state, servers can be customised and secured without rebuilding or patching the client, and server-side and client-side mods can be managed separately.

## How it works

Most of the current work is going through game mechanics, scripts and scripted sequences and making them behave with more than one player. Each one is solved in one of two ways:

- it stays in the shared world, where everyone sees the same thing (with respawn timers where needed), or
- each character gets its own copy to interact with.

The second is used wherever a shared copy could let one player block another, for example a quest item someone else already took, a scripted scene, or an NPC that a quest moves around. Journals, dialogue and quest progress are already per character.

A party system that shares quest progress between its members is planned.

## Mods

Content mods such as Tamriel Rebuilt and Project Tamriel are a high priority. Since the server is still OpenMW underneath, they should need little to no mod-specific work.

**Tamriel Rebuilt is the first proof of that. With Tamriel Data, the mainland and its faction integration loaded, players can join a server in the city of Narsis, talk and trade with its people, and loot the world around them. Its scripts, both mwscript and Lua, run on the server just as they would in single-player, and the project contains no code written specifically for Tamriel Rebuilt.** Loading its densest city cells still causes a brief hitch on the server, which is being worked on.

## Long term

Scaling a single server up, and later out across several servers, towards much larger player counts.

## Playing

Windows builds are on the [releases page](https://github.com/WoefulWolf/openmw-mp/releases). You need your own copy of Morrowind.

1. Install OpenMW Multiplayer. It installs beside a normal OpenMW install, not over it.
2. Run the launcher and point it at your Morrowind `Data Files`, as you would for OpenMW. Enable the same content files, in the same order, as the server you want to join. The server turns away clients whose load order differs.
3. Press Play. In the main menu, choose **Multiplayer** and enter the server address (`host:port`, the default port is 7353), your account name and a password. An account that doesn't exist yet is created the first time you log in.
4. Pick one of your characters, or type a name to create a new one.

New Game and Load Game still work as normal single-player OpenMW.

## Hosting a server

1. Make a folder for the server, for example `server`, with an `openmw.cfg` in it:

   ```ini
   data="C:/Games/Morrowind/Data Files"
   fallback-archive=Morrowind.bsa
   fallback-archive=Tribunal.bsa
   fallback-archive=Bloodmoon.bsa
   content=Morrowind.esm
   content=Tribunal.esm
   content=Bloodmoon.esm
   user-data="C:/openmw-server/userdata"
   ```

   The content files and their order are what clients have to match.

2. Start it:

   ```
   openmw-server --config server --start ToddTest
   ```

   `--start ToddTest` parks the engine's own built-in player in a small test interior, so it doesn't keep any extra cells loaded.

3. Allow UDP port 7353 through your firewall and forward it on your router if players join from outside your network.

Characters are saved to `multiplayer.sqlite3` in the server's user data folder, and the log is `openmw-server.log` in the config folder. Stop the server with Ctrl+C; it finishes the current tick, saves, and tells everyone it is shutting down.

## Server command line options

The server also takes OpenMW's usual options (`--config`, `--data`, `--content`, `--user-data`, `--start` and so on).

    Syntax: openmw-server <options>
      --port arg (=7353)                    UDP port players connect to, 0 for no
                                            networking
      --tick-rate arg (=30)                 simulation ticks per second
      --spawn arg (=Seyda Neen)             exterior location where joining players
                                            appear: a town, a cell "x,y", or a
                                            position "x,y,z"
      --spawn-towns arg                     comma-separated towns: new characters
                                            start in each in turn instead of at
                                            --spawn
      --skip-chargen [=arg(=1)] (=0)        new characters start in the spawn town
                                            instead of on the prison ship
      --start-class arg                     skip character creation and make each
                                            new character a level 1 character of
                                            this class
      --start-item arg                      item each joining player is given
                                            (repeat for more); RECORD:COUNT for
                                            more of it
      --database arg                        the SQLite file characters are saved in
                                            (default: multiplayer.sqlite3 in the
                                            user data folder)
      --linger arg (=10)                    seconds a disconnected player's body
                                            stays in the world before the character
                                            is saved away
      --respawn-minute arg (=60)            seconds a minute of the respawn timers
                                            lasts
      --chase-evade [=arg(=1)] (=1)         an actor that gives up a chase heals and
                                            can't be hurt until it is back home
      --report-interval arg (=10)           seconds between tick timing log lines
      --tick-log arg                        write one CSV row per tick to this file
      --duration arg (=0)                   seconds to run, 0 for no limit

The remaining options (`--test-console`, `--story-test`, `--door-test`, `--item-test`, `--container-test`, `--walk`, `--test-players`) are for automated tests. Never turn on `--test-console` on a public server: it lets clients run console commands as their character.

## Client command line options

`openmw-mp` takes all of OpenMW's options, plus these. Without `--connect` it opens the main menu as usual.

    Syntax: openmw-mp <options>
      --connect arg                         join the server at HOST:PORT straight
                                            away, skipping the menu
      --account arg                         your account on the server (created the
                                            first time you log in; default: the
                                            character's name)
      --password arg                        your account's password
      --name arg                            the character to play (a new name makes
                                            a new character); leave it out to list
                                            your characters
      --delete-character arg                delete the character given with --name;
                                            type its name again here to confirm

## Configuration

The client uses OpenMW's normal configuration: `openmw.cfg` and `settings.cfg` in the user config folder (`Documents\My Games\OpenMW` on Windows), the same folder a regular OpenMW install uses. The join window remembers the last server and account in `multiplayer.cfg` in that folder; the password is never saved.

The server reads `openmw.cfg` from the folder its executable is in, then from any `--config` folder, so its data paths and content list live there (see [Hosting a server](#hosting-a-server)). Anything set on the command line can go in that `openmw.cfg` instead, written as `option=value` (for example `port=7353` or `spawn=Balmora`).

---
Original README follows below.

OpenMW
======

OpenMW is an open-source open-world RPG game engine that supports playing Morrowind by Bethesda Softworks. You need to own the game for OpenMW to play Morrowind.

OpenMW also comes with OpenMW-CS, a replacement for Bethesda's Construction Set.

* Version: 0.52.0
* License: GPLv3 (see [LICENSE](https://gitlab.com/OpenMW/openmw/-/raw/master/LICENSE) for more information)
* Website: https://www.openmw.org
* IRC: [#openmw on irc.libera.chat](https://web.libera.chat/#openmw)
* Discord: [official server](https://discord.com/servers/openmw-260439894298460160)
* Matrix #openmw-space:openmw.org
* _Note_: IRC, Discord, and Matrix are bridged to each other.

Font Licenses:
* DejaVuLGCSansMono.ttf: custom (see [files/data/fonts/DejaVuFontLicense.txt](https://gitlab.com/OpenMW/openmw/-/raw/master/files/data/fonts/DejaVuFontLicense.txt) for more information)
* DemonicLetters.ttf: SIL Open Font License (see [files/data/fonts/DemonicLettersFontLicense.txt](https://gitlab.com/OpenMW/openmw/-/raw/master/files/data/fonts/DemonicLettersFontLicense.txt) for more information)
* MysticCards.ttf: SIL Open Font License (see [files/data/fonts/MysticCardsFontLicense.txt](https://gitlab.com/OpenMW/openmw/-/raw/master/files/data/fonts/MysticCardsFontLicense.txt) for more information)

Current Status
--------------

The main quests in Morrowind, Tribunal and Bloodmoon are all completable. Some issues with side quests are to be expected (but rare). Check the [bug tracker](https://gitlab.com/OpenMW/openmw/-/issues/?milestone_title=openmw-1.0) for a list of issues we need to resolve before the "1.0" release. Even before the "1.0" release, however, OpenMW boasts some new [features](https://wiki.openmw.org/index.php?title=Features), such as improved graphics and user interfaces.

Pre-existing modifications created for the original Morrowind engine can be hit-and-miss. The OpenMW script compiler performs more thorough error-checking than Morrowind does, meaning that a mod created for Morrowind may not necessarily run in OpenMW. Some mods also rely on quirky behaviour or engine bugs in order to work. We are considering such compatibility issues on a case-by-case basis - in some cases adding a workaround to OpenMW may be feasible, in other cases fixing the mod will be the only option. If you know of any mods that work or don't work, feel free to add them to the [Mod status](https://wiki.openmw.org/index.php?title=Mod_status) wiki page.

Platform Support
------------------

The officially supported platforms at this time are:

- Windows 10 or later
- macOS 14.8 or later
- Linux

We do not support 32-bit platforms.

We welcome efforts to add more supported platforms!

Getting Started
---------------

* [Installation instructions](https://openmw.readthedocs.io/en/latest/manuals/installation/index.html)
* [Build from source](https://wiki.openmw.org/index.php?title=Development_Environment_Setup)
* [Report a bug](https://gitlab.com/OpenMW/openmw/issues) - read the [guidelines](https://wiki.openmw.org/index.php?title=Bug_Reporting_Guidelines) before submitting your first bug!
* [Known issues](https://gitlab.com/OpenMW/openmw/issues?label_name%5B%5D=Bug)

Contributing
---------

Not sure what to do with all your free time? OpenMW is always looking for new contributions. [See here for how to contribute.](./CONTRIBUTING.md)

The data path
-------------

The data path tells OpenMW where to find your Morrowind files. If you run the launcher, OpenMW should be able to pick up the location of these files on its own, if both Morrowind and OpenMW are installed properly (installing Morrowind under WINE is considered a proper install).

Command line options
--------------------

    Syntax: openmw <options>
    Allowed options:
      --config arg                          additional config directories
      --replace arg                         settings where the values from the
                                            current source should replace those
                                            from lower-priority sources instead of
                                            being appended
      --user-data arg                       set user data directory (used for
                                            saves, screenshots, etc)
      --resources arg (=resources)          set resources directory
      --help                                print help message
      --version                             print version information and quit
      --data arg (=data)                    set data directories (later directories
                                            have higher priority)
      --data-local arg                      set local data directory (highest
                                            priority)
      --fallback-archive arg (=fallback-archive)
                                            set fallback BSA archives (later
                                            archives have higher priority)
      --start arg                           set initial cell
      --content arg                         content file(s): esm/esp, or
                                            omwgame/omwaddon/omwscripts
      --groundcover arg                     groundcover content file(s): esm/esp,
                                            or omwgame/omwaddon
      --no-sound [=arg(=1)] (=0)            disable all sounds
      --script-all [=arg(=1)] (=0)          compile all scripts (excluding dialogue
                                            scripts) at startup
      --script-all-dialogue [=arg(=1)] (=0) compile all dialogue scripts at startup
      --script-console [=arg(=1)] (=0)      enable console-only script
                                            functionality
      --script-run arg                      select a file containing a list of
                                            console commands that is executed on
                                            startup
      --script-warn [=arg(=1)] (=1)         handling of warnings when compiling
                                            scripts
                                            0 - ignore warnings
                                            1 - show warnings but consider script as
                                            correctly compiled anyway
                                            2 - treat warnings as errors
      --load-savegame arg                   load a save game file on game startup
                                            (specify an absolute filename or a
                                            filename relative to the current
                                            working directory)
      --skip-menu [=arg(=1)] (=0)           skip main menu on game startup
      --new-game [=arg(=1)] (=0)            run new game sequence (ignored if
                                            skip-menu=0)
      --encoding arg (=win1252)             Character encoding used in OpenMW game
                                            messages:

                                            win1250 - Central and Eastern European
                                            such as Polish, Czech, Slovak,
                                            Hungarian, Slovene, Bosnian, Croatian,
                                            Serbian (Latin script), Romanian and
                                            Albanian languages

                                            win1251 - Cyrillic alphabet such as
                                            Russian, Bulgarian, Serbian Cyrillic
                                            and other languages

                                            win1252 - Western European (Latin)
                                            alphabet, used by default
      --fallback arg                        fallback values
      --no-grab [=arg(=1)] (=0)             Don't grab mouse cursor
      --export-fonts [=arg(=1)] (=0)        Export Morrowind .fnt fonts to PNG
                                            image and XML file in current directory
      --activate-dist arg (=-1)             activation distance override
      --random-seed arg (=<impl defined>)   seed value for random number generator
