# The .gdbp blueprint format (version 1)

A blueprint is a JSON text file with the extension `.gdbp`. Only Blueprint Builder reads it.
Claude writes these files from your images and instructions. The mod turns them into Geometry Dash objects.

**Units:** positions and sizes are in **blocks** (1 block = 30 GD units), and `y` goes up.
The only exception is `raw` objects, which use GD units.

## Top level

```json
{
  "format": "GDBP",          // required
  "version": 1,
  "name": "Purple Tower",
  "notes": "shown in the panel",
  "anchor": "screen",        // "screen" (middle of the view) or "ground" (y = 0 sits on the ground)
  "reuseColors": true,       // reuse an existing channel that already has exactly this color
  "colors": { "<key>": { "rgb": "#RRGGBB", "opacity": 1.0, "blending": false } },
  "variation": { "default": 0.2, "rotate": 8, "scale": 0.15, "shift": 0.2, "bright": 0.15 },
  "reference": { "png": "<base64>", "x": 0, "y": 0, "w": 10, "h": 6, "opacity": 0.35 },
  "rawColors": { "5": "<key>" },  // channel number used in raw objects -> color key
  "parts": [ { "name": "walls", "on": true, "layer": "B2", "z": 0, "col": "<key>", "items": [ ... ] } ]
}
```

- **Colors** are keys, not channel numbers. At build time, the mod gives each key a free channel from 1 to 999. A channel is never treated as free if any of these is true:
  - its color, opacity, blending, copy or player color was changed (a channel with only a changed opacity counts as used),
  - any object uses it,
  - any trigger targets it or copies from it.
- **Variation:** `default` is where the slider starts (0 to 1). The other values are the most each object can change when the slider is at 100%: rotation in degrees, scale as ±fraction, shift in blocks, and brightness. Set `"vary": false` on a part or item to keep it exact.
- **Parts** can be switched on and off in the panel. Any style set on a part is passed down to its items.

## Style keys (on parts, groups and items)

| key | meaning |
|---|---|
| `col` | main color: a color key, or a fixed channel number (for example 1004 = Obj, 1010 = black) |
| `col2` | detail color, same rules |
| `layer` / `zl` | Z layer: B5 B4 B3 B2 B1 T1 T2 T3 T4 |
| `z` | Z order (number) |
| `vary` | `false` = the variation slider does not move this |

## Items (`"t": ...`)

| type | fields | what the mod builds |
|---|---|---|
| `obj` | `id` (number or list), `x`, `y` (center), `s`/`sx`/`sy`, `rot`, `fx`, `fy` | one object. A list of ids means one is picked at random (Reroll changes it) |
| `rect` | `x`, `y` (bottom-left), `w`, `h`, `id`=211, `size`=1, `mode` | `stretch` (one object scaled to fill), `tile` (a grid of objects), or `outline` (4 bars, `thick`) |
| `line` | `x1`,`y1`,`x2`,`y2`, `thick`=0.15, `id`=211, `mode` | `stretch` (one rotated object), or `dots` (`step`, `s`) |
| `circle` | `x`, `y` (center), `r`, `fill`=true, `res`, `thick`, `segments` | filled circle made of horizontal strips, or a ring made of rotated segments |
| `pixels` | `x`, `y` (bottom-left), `px`=0.25, `rows` (top row first), `pal` {char: color key or channel}, `merge`=true | pixel art. Pixels of the same color are merged into as few stretched squares as possible. `.` and space are empty |
| `scatter` | `x`,`y`,`w`,`h`, `count`, `id`, `s` [min,max], `rot` [min,max], `seed` | objects sprinkled at random over an area, always in the same places for the same seed |
| `raw` | `s` (`"1,211,2,15,..."`, several objects separated by `;`) or `list`, `cmap`, `blocks` | exact GD object strings, with positions relative to the origin. Group IDs (57) are always removed |
| `group` | `x`, `y`, `items` | moves its items together |
| `repeat` | `n`, `dx`, `dy`, `x`, `y`, `items` | copies its items `n` times, shifted each time |

`id` defaults to 211 (a plain 1-block square). `size` is the object's normal size in blocks, which the mod needs to scale it correctly (211 = 1).

## Exports (the learning loop)

**Pause menu → Blueprint → Export selection** saves the selected objects as a `.gdbp` file with `"kind": "export"`:
- the objects are stored as `raw` items, with positions relative to the middle of the selection,
- the colors they use are included, and group IDs are removed.

The export is a normal blueprint, so it can also be loaded back into the mod. Send it to Claude so the next blueprints copy the objects, sizes and colors you actually use.

## Groups and triggers (mod v1.1)

Blueprints can name groups. The mod gives every name a **free group ID** (one nothing in your level uses yet, not even as a trigger target), so building never mixes with your own groups.

- On parts or items: `"groups": ["armA", "lights"]`.
- In `raw` objects: write placeholder numbers in key 57 (groups), 51 (target group) and 71 (center/secondary group), and map them at the top level: `"rawGroups": {"3": "armA", "4": "armA_center"}`.
- Color triggers: keys 23 (target color) and 50 (copied color) are remapped through `rawColors`, so they follow the channels the mod picked.
- Move trigger offsets (28, 29) and rotate degrees (68) follow the panel's **size** and **Flip**.
- Group numbers that are not listed in `rawGroups` are still removed, so plain decoration stays group-free.
