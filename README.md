# brute force dx

brute force, the og xbox one, w **online play**. campaign co-op n deathmatch over the internet w a room code. the game shipped w system link only, so back then u needed two xboxes, two tvs n a friend who drives

## whats in it

- **online play** right in the menus, next to single console n system link. one hosts, reads the code out loud, the other one types it in
- **campaign co-op**, 2 xboxes, all the way into the next mission
- **deathmatch n squad deathmatch** the same way
- **scores** after every mission: kills, headshots, objectives. shoot ur buddy n it costs u
- **friends**: see whos on, invite em, they join without typin a code. ur records n achievements go on [xboxhomebrew.store](https://xboxhomebrew.store)
- **messages**: write to a friend right in the menus, type it urself or pick a ready one. game nights from the site show up in there too
- hold **back** while playin to see whos on, kills n the ping
- the regular system link still works, both boxes need dx tho
- **says so when theres a new build**. a blade slides in, hit update now n nomad gets it n starts the game again

## just wanna play

get [nomad](https://github.com/JizzyRivers/proteus) on ur xbox, 0.9 has it in it. it makes the dx version from ur own copy, us version, unpacked or a `.cci` / `.iso`. ur own xbe is kept, switch back whenever

u need a modded xbox thats plugged into ur router. 64 MB is enough. both of u need the same build

friends need an account: link ur xbox in nomad once (white button). u dont need one to play

## what works, what aint proven

- mission 1 start to finish on a real xbox w xemu on the other end, more than once, the longest one 12 minutes n 22,160 ticks, normal speed the whole time, then into mission 2
- 5 minute deathmatches xemu to xemu, 8,633 of 8,633 ticks the same
- **one time the connection dropped at the end of mission 1** n nobody found out why. every run after that was clean. happens to u? open an issue n say wat u were doin
- two real xboxes together: nobody did that yet
- missions after the first two: nobody played em thru online yet
- messages went back n forth between two xemus fine, game nights n real xboxes: not tested yet
- build 4 says wats wrong when the server or the internet is gone. xemu only so far
- build 5 has ur friends avatars, frames n name colors. that part ran on a real xbox, the update blade n an online mission only in xemu
- squad deathmatch connects n runs in sync, but only got tested w players that dont shoot
- the player list on **back** only ran in xemu so far
- 2 xboxes per room for now, not 4
- deathmatch scores w real people shootin each other could use more eyes too

## build it

windows, python 3 w `capstone`, git, the xbox sdk w visual c++ 7.1, n ur own us copy of the game

```
git clone --recurse-submodules https://github.com/JizzyRivers/brute-force-dx
```

copy `config.example.json` to `config.json`, fill in where ur stuff is, then

```
python build.py          out/console.xbe for a hard drive, out/debug.xbe for a debug console
python build.py --iso    a disc image for xemu too
```

## how it works

- brute force does system link in lockstep: every xbox runs the whole game n they only send each other the buttons
- our code goes in a new section behind the game. the game asks its network library for stuff, n ours answers insteada that: it makes up a small local network n sends everything thru the room (`src/bf_net.c`, `src/bf_room.c`)
- the buttons get sent more ticks ahead the worse the ping is, so it stays at 30 fps
- a pentium 3 n an emulator dont agree on wat a sine is, n one wrong bit ends the game. so 400-something spots in the math got replaced w ones that come out the same everywhere (`steady.py`)
- the menus are the games own, we just hand it longer ones (`src/bf_menu.c`)

the netplay is its own repo, [xboxgames-online](https://github.com/JizzyRivers/xboxgames-online), in `netplay/` as a submodule. same one [timesplitters dx](https://github.com/JizzyRivers/timesplitters-dx) uses. u can run ur own relay too, press **X** in online play to put the address in

## licence stuff

- our code is bsd 2 clause or cc0, who made wat is in [NOTICE.md](NOTICE.md)
- dont post xbes or isos built w this, theyre full of the games code. share the patch, everybody brings their own disc
