# Keyboard shortcuts

*Edit > Keyboard Shortcuts* (Ctrl+Alt+', also in Help and Preferences).

## How it works

| Part | Does |
| --- | --- |
| `ui/Shortcuts/ShortcutCommands.cpp` | every command: id, scope, group, name. The only list |
| `ui/Shortcuts/ShortcutPresets.cpp` | the built-in presets' keys; preset files |
| `ui/Shortcuts/ShortcutBindings.cpp` | keys per command, conflicts, which command a key runs |
| `ShortcutRegistry` | the keys in use, and which are live in the active panel |
| `CommandKeys.qml` | the only listener: one `Shortcut` per command, triggering its `CommandAction` |
| `ShortcutEditor`, `ShortcutsDialog.qml` | the dialog, on a copy until OK |

To add a command: add it to `commands()`, give it a `CommandAction` with that
id, and, if it should have one, a key in `kAfterEffects` and the presets
where that differs. A command without an action is logged as a warning and
fails `tst_shortcutsapp`.

**Scopes.** Application keys work everywhere. Viewport, Timeline, Graph Editor
and Camera Rig keys work while that panel is active (the one clicked last,
outlined) and win over an application key. The Camera Rig keys are active in
the viewport while looking through a rig, and in the Inspector showing one.
Two commands of one scope cannot share a key.

**Not shortcuts.** While a text or number field is being typed in, none fires.
Escape is listed but fixed: it puts back a drag, then leaves click to focus,
then clears the selection. Tab, the Windows key, Alt+F4, Ctrl+Alt+Del and
Alt + a menu's letter are refused. Escape and Enter inside a text field belong
to the field. Keys go by their place on the keyboard, so they work with a
Hebrew layout. A number-pad key without a command of its own does what the
main key does.

**Mouse.** Alt+drag orbits, Ctrl+Alt+drag looks, middle drag pans, right drag
and the wheel zoom, in every preset. *Navigate (hold and drag)* is one more key
for Alt's part (Houdini: Space).

## Presets

Built-in presets are read-only. Changing one and pressing OK keeps the changes
in use, marked *(modified)*; *Save As* makes a preset of them. Changes to one of
your own presets are saved in it by OK. Files are in
`%APPDATA%\SpatialAe\shortcuts`: one JSON file per preset, and `active.json` (the one
in use). A file that cannot be read is left alone and ignored; a damaged
`active.json` is set aside. Keys changed in versions before presets become the
preset *My Shortcuts* once, unless the default has them anyway.

### Not one to one

| Preset | Key | There | In SpatialAe |
| --- | --- | --- | --- |
| After Effects, Maya, 3ds Max, Houdini | V / Q / Q / S | Select tool | Move: SpatialAe has no tool that only selects, every tool selects |
| After Effects | P, R, S | show that property in the Timeline | the Move, Rotate and Scale tool |
| After Effects | T | show Opacity | none: SpatialAe has no opacity tool |
| After Effects | 4, 5, 6 | position, scale, rotation gizmo | bookmarks 4 to 6, as 1 to 9 are bookmarks |
| Blender | G, R, S | start moving at once | choose the tool; then drag the gizmo |
| 3ds Max | P | perspective view | switches perspective and orthographic |
| Houdini | Space | hold to navigate | the same in the viewport; Up or Shift+Space plays |
| Houdini | S, G | select, home | Move, Frame All |
