# To-do

What Source2Mod does not have yet. The core and its C++ / SourcePawn API are
worked on in this repository; plugins live in repositories of their own and
build on the API.

## Base plugins

SourceMod shipped a set of base plugins that made it work "out of the box".
Source2Mod's equivalents are written, each a SourcePawn plugin in a repository
of its own, translated into every language of `configs/languages.cfg`:

- [AdminCommands_s2m](https://github.com/SlynxCZ/AdminCommands_s2m) -- kick,
  slay, slap, respawn, team, swap, map, rcon, cvar, exec, who and an admin
  menu (basecommands, playercommands, adminmenu).
- [Bans_s2m](https://github.com/SlynxCZ/Bans_s2m) -- bans by SteamID or IP
  with a duration and a reason, in SQLite or MySQL, checked on connect
  (basebans).
- [AdminChat_s2m](https://github.com/SlynxCZ/AdminChat_s2m) -- announcements
  in chat, center and hint, admin chat, private messages, the `@` shortcuts
  (basechat).
- [Comms_s2m](https://github.com/SlynxCZ/Comms_s2m) -- mute, gag and silence,
  for the session or timed, in SQLite or MySQL (basecomm).
- [FunCommands_s2m](https://github.com/SlynxCZ/FunCommands_s2m) -- beacon,
  freeze, burn, the bombs, gravity, blind, noclip (funcommands).
- [Votes_s2m](https://github.com/SlynxCZ/Votes_s2m) -- custom votes, vote
  kick, vote ban and vote map on center menus (basevotes).
- [MapChooser_s2m](https://github.com/SlynxCZ/MapChooser_s2m) -- rock the
  vote, nominations, the end-of-map vote and the next map (mapchooser,
  rockthevote, nominations, nextmap).
- [ReservedSlots_s2m](https://github.com/SlynxCZ/ReservedSlots_s2m) -- slots
  kept for players with `admin.reservation` (reservedslots).
- [AntiFlood_s2m](https://github.com/SlynxCZ/AntiFlood_s2m) -- chat flood
  protection (antiflood).

Still open:

- **Command rate limit** -- AntiFlood_s2m limits chat lines only, as
  SourceMod's antiflood does; console commands have no rate limit.
- **Bans web panel** -- Bans_s2m keeps its bans in the database, but nothing
  shows or edits them on the web yet.
- **Not yet tested with real clients** -- ReservedSlots_s2m turning a player
  away and making room on connect (bots do not connect through that path), and
  AntiFlood_s2m blocking a real player's chat line.

## Starter bundle

A set of first plugins to ship next to the core, so a fresh server has
something to run: helpers like the HUD manager
([CustomhudManager_s2m](https://github.com/SlynxCZ/CustomhudManager_s2m):
on-screen texts, toasts, timers and HUD menus), plus the base plugins above.
Each of them is released on its own; there is no bundle yet.

## Core

The pieces that were listed here are in: translations, files and KeyValues
with a streaming parser, utilities (strings, sorting, regex, profiler, time,
file logging, IntMap), SQL with MySQL and SQLite drivers, targeting with
immunity, the menu builder, client helpers, client preferences, GeoIP, map
lists and next map, feature checks and the game constants (`DMG_*`,
`HITGROUP_*`, `MOVETYPE_*`, `COLLISION_GROUP_*`, `PATTACH_*`, teams) -- in C++
and in SourcePawn. Since then also: one hook API for game functions and engine
callbacks (`ISource2ModHooks`, SDKHooks-style entity points), entity and
entity-output listeners, game functions described in gamedata, the schema
helpers served by the core, C++ calling scripts' natives and forwards,
SourcePawn 2.0, crash reports that name the SourcePawn plugin and function,
hot reload of scripts on Linux and Windows, and custom menu instances and menu
cooldown handlers in SourcePawn.

Still open:

- **Menu keys without binds, keys 1, 2, 4 and 5** -- the view flicks for one
  frame when the player has no real weapon in that slot (the fake key weapon
  is then alone in its gear slot). Keys 3 and 6-9 do not flick. No fix found
  without a client addon.
