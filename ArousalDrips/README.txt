Arousal Drips 0.9.1 beta
========================

Your character drips as her arousal rises. Thin, see-through strands form at the
vaginal opening, stretch slowly under their own weight, break and fall. Light glints
along the strand now and then, and a thinner thread often comes along with the main one.
Strands bump into and slide along the thighs and calves. The collision is measured from
your own body, as the game shows it: your BodySlide preset, and LooksMenu body morphs too
(it measures again whenever the body changes).
Drips stop while something worn covers the vagina (panties, trousers, a suit, any slot, any
mod: the plugin looks at the cloth itself) and come back when it is off. Skirts and open
clothes let them through.

The effect follows Sex Attributes' arousal (FPA_Value_Arousal) on the player only.
Drips start at 85% arousal, come a little more often towards 100% and stop below 75%.
Drops already falling finish their fall. It does not depend on AAF scenes.


Requirements
------------
- Fallout 4 1.10.163 (the "old gen" version)
- F4SE 0.6.23
- Sex Attributes 2.8.0

Recommended
-----------
- Anatomy. With it, drips start inside the canal and follow your own body and its
  BodySlide sliders. Without it, they start at a fixed point near the pelvis.

No .esp, nothing to build in BodySlide. The only script, ArousalDrips.pex, is for other mods
to read the drip state (see For mod authors).


Installation
------------
Install the archive with your mod manager (MO2 or Vortex) and start the game through
F4SE. Raise arousal to 90% or more and look at your character in third person.

To uninstall, remove the mod. It does not touch your save.


Settings
--------
Data\F4SE\Plugins\ArousalDrips.ini. The game reads it again every two seconds, so you
can change values with the game open and see the next drip. The most useful ones,
all under [Drips]:

- StartArousal / StopArousal: when drips begin and when they stop.
- SlowInterval / FastInterval: average seconds between drips at StartArousal and at 100.
- StretchSeconds / BreakLength: how slowly a drip stretches and how long it gets
  before it breaks.
- Thickness: thickness of the strand.
- Companion: chance (0 to 1) of a thin second thread. 0 turns it off.
- Sparkle: 1 shows the glints, 0 hides them. SparkleSize and SparkleEvery change their
  size and how often they show.
- CanalOut: with Anatomy, lower values start the drips deeper inside.
- CoverCheck: 1 stops drips under clothes. CoverRadius: how close cloth must be to count.
  CoverIgnore: shape names never treated as clothes; add a garment's name (it is written in
  the log with DebugLog=1) to let drips through it.
- Gloss / Shine: how glossy the strand looks.
- Collision: 1 on, 0 off. CollisionScale below 1 lets strands get closer to the skin,
  above 1 keeps them further away. CollisionLive 0 measures only the body file
  (no LooksMenu morphs). CollisionBody: only if your body .nif is somewhere
  unusual (a path inside Data).
- DebugLog: 1 writes every drip to Documents\My Games\Fallout4\F4SE\ArousalDrips.log.
  Send that file when you report a problem.


For mod authors
---------------
ArousalDrips.GetDripState() (global native, plugin version 20 and up) returns 0 when the
player is not dripping, 1 while she drips and 2 when she would drip but something worn
covers the outlet. Check F4SE.GetPluginVersion("ArousalDrips") >= 20 before calling it.
Source: Data\Scripts\Source\User\ArousalDrips.psc.


Known limits (beta)
-------------------
- Collision covers thighs and calves only (not hands, belly or butt).
- Player character only.
- The wet skin layer seen in earlier tests is not part of this release; it will come
  in an update.


Credits
-------
- Drip physics adapted from fo4-ocbpc by ReidenXerx, based on OStrands by LilRicefield.
- Strand meshes from Anatomy by ReidenXerx.
- See-through material settings from the wet material of Vtaw Wardrobe 9 by Vtaw.
- F4SE team.

Licence: GNU GPL version 3 (see COPYING and NOTICE.txt). The full source is published
alongside as ArousalDrips-0.9.1-beta-Source.zip.
