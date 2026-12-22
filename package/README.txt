VROID AVATARS FOR STAR WARS BATTLEFRONT II (2005, STEAM)
========================================================

INSTALL
-------
1. In Steam, right-click the game > Manage > Browse local files.
   You will see a folder called GameData.
2. Open this zip and drag its GameData folder onto that window.
   (dinput8.dll must end up next to BattlefrontII.exe.)

That is all. The game's own files are not changed.


ADD YOUR AVATARS
----------------
Put .vrm files into the folder of the unit they should replace:

   GameData\VRoid\Units\Empire\Stormtrooper\
   GameData\VRoid\Units\Republic\Clone Trooper\
   GameData\VRoid\Units\Rebel Alliance\Hero - Princess Leia\
   ...

- Put in as many as you like. Every time that unit spawns, one is picked
  at random. There is no fixed limit. The game is a 32-bit program, so only
  its memory decides how many fit into one battle; with very many, each
  battle draws a new selection.
- The same file may be used for several units.
- "_All Imperial soldiers" and the like cover every ordinary soldier of
  that faction whose own folder is empty. Heroes are not included.
- To go back to the original look, remove the .vrm file.

Then start the game. The first start after a change shows a small progress
window while the avatars are converted (a few seconds each). After that the
game starts normally.

In VRoid Studio use "Export as VRM". Both VRM 0.0 and VRM 1.0 work. The
avatar keeps its own proportions and is scaled to the height of the unit.
Meshes and textures are used in full quality, so there is no need to reduce
anything when exporting.

Hair, skirts and accessories move with the physics set up in the avatar
(the "spring bones" from VRoid Studio), including its collision shapes.


CUSTOM ANIMATIONS FROM MIXAMO (OPTIONAL)
----------------------------------------
Without them, avatars use the unit's own animations.

1. On mixamo.com choose an animation. Any character is fine.
   Download as FBX Binary, 30 frames per second. Tick "In Place" for
   walking and running if it is offered.
2. Rename the file to say what it replaces, for example  run.fbx
3. Put it in one of these places:

   VRoid\Units\Empire\Stormtrooper\Animations\   for that unit
   VRoid\Animations\                             for every avatar

   For just one avatar, make a folder inside the unit's folder and put the
   .vrm and its .fbx files in there together:

   VRoid\Units\Empire\Stormtrooper\Alice\Alice.vrm
   VRoid\Units\Empire\Stormtrooper\Alice\run.fbx

   One avatar's own file wins over the unit's, which wins over the general.

File names you can use:

   idle  idle2  idle3  turn left  turn right
   walk
   run  run backward  sprint
   crouch  crouch walk  crouch walk backward
   jump  fall  land  roll
   shoot  reload  crouch shoot  crouch reload
   death forward  death backward  death left  death right
   hit front  hit back  hit left  hit right
   get up front  get up back

These replace the animations used with rifles, which most other weapons share.
Put a weapon in front to replace only that one:  pistol idle.fbx,
bazooka run.fbx, tool idle.fbx

The game's own animation table has room for about three different sets of
custom animations in one battle. Units beyond that use their normal
animations. If you also install the BF2GameExt mod, which enlarges that
table, this mod notices and uses the extra room.


UNITS FROM OTHER MODS
---------------------
Make a folder in  VRoid\Units\Custom  named after the unit's class, for
example  VRoid\Units\Custom\rep_inf_ep3_arc\  and put the .vrm in it. All
names found in your game are listed in  VRoid\Cache\unit names found.txt
once you have added at least one avatar.


GOOD TO KNOW
------------
- Avatars appear in single player: Instant Action, Galactic Conquest and
  the campaign. In multiplayer everything looks original, on purpose.
- First-person arms and the character on the spawn screen stay original.
- Droidekas and vehicles cannot be replaced.
- If a class has a unit limit, the count on the spawn screen does not
  include soldiers that wear an avatar.
- The original game draws only nine soldiers in full detail at a time. This
  mod raises that to about ninety, so avatars stay detailed in big battles.
- Two-handed weapon holds are made for the original body. On very long or
  short arms the left hand may not touch the weapon exactly.


IF SOMETHING IS WRONG
---------------------
- VRoid\Converter log.txt  says what happened to each avatar.
- VRoid\Game log.txt  says what happened inside the game.
- Nothing changes in the game: check that dinput8.dll is next to
  BattlefrontII.exe. If there is no "Game log.txt", the game did not load
  the mod. On Linux/Steam Deck set the launch options of the game to
      WINEDLLOVERRIDES="dinput8=n,b" %command%
- Your antivirus may be suspicious because the files are not signed. The
  full source code is in the project this download came from.
- Another mod already uses dinput8.dll (for example BF2GameExt): keep
  theirs, and rename this one to dinput8_vroid.dll.
- Stutter on an old computer: set Triangles to 8000, DistantTriangles to 2000
  and TextureSize to 1024 in VRoid\Settings.ini.
- Double-click "VRoid Converter.exe" to convert without starting the game.
  Hold Shift while doing so to convert everything again.

UNINSTALL
---------
Delete GameData\dinput8.dll and the folder GameData\VRoid.


This mod contains no material from the game, VRoid or Mixamo. It uses cgltf,
stb, ufbx and meshoptimizer, and engine details documented by BF2GameExt; see
Licenses.txt. Please respect the terms of use
of the avatars you load. Not affiliated with Lucasfilm, Pandemic, pixiv or Adobe.
