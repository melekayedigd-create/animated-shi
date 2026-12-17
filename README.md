# Blueprint Builder (Geode mod for Geometry Dash 2.2091, Geode 6.1.0)

Send Claude an image and say what you want built from it. Claude sends back a `.gdbp` blueprint file, and this mod builds it in the editor.

## Get the .geode file
1. Upload everything in this folder to a GitHub repo.
2. GitHub's drag-and-drop skips the `.github` folder. If `.github/workflows/multi-platform.yml` is missing in the repo, add it by hand: **Add file → Create new file**, type the name `.github/workflows/multi-platform.yml`, and paste the file's contents.
3. Open the **Actions** tab and wait for the build to go green. Download the `blueprint-builder` artifact. The `.geode` file is inside.
4. Install it on your tablet the way you usually install your mods.

## Use it
1. In the editor, open the **pause menu** and tap **Blueprint**.
2. Tap **Load blueprint** and pick the `.gdbp` file. The pause menu closes and a see-through **ghost** of the build appears in the middle of the screen.
3. Use the panel at the top of the screen:
   - **< ^ v >** move the ghost. **Step** changes how far one tap moves it (1/2, 1 or 5 blocks).
   - **Here** moves the ghost to the middle of the screen (scroll the editor first, then tap it).
   - **Flip** mirrors the build. **- / +** make it smaller or bigger.
   - **Variation** slider adds small random changes to rotation, size, position and brightness. **Reroll** gives a new random mix.
   - **Ref** shows or hides the original image behind the ghost, if the blueprint includes it.
   - The part buttons (green = on) choose which parts get built.
   - **Speed**: Instant, Fast, Slow or Cinematic (watch it build piece by piece). **Finish now** completes a slow build straight away.
   - **BUILD** places the objects. **Cancel** closes without building. **Hide** shrinks the panel.
4. To undo a build: **pause → Blueprint → Undo last build**. It removes every object from that build and resets any color channels the build had set. Each build can be undone, starting with the most recent one.

## Groups and triggers
Blueprints can now include triggers (move, rotate, spawn, ...). Every named group in a blueprint gets a group ID that is free in your level. The panel shows how many groups a blueprint uses. Undo removes the triggers too.

## Colors
The mod only uses **free** channels (1–999). A channel counts as used if:
- its color, opacity or blending was changed (a channel with only a changed opacity is **not** free),
- any object uses it,
- or a trigger targets it or copies it.

If the level already has a channel with exactly the same color, the mod reuses that one. It never adds group IDs.

## The learning loop
Select some objects you built or fixed, then **pause → Blueprint → Export selection**. The mod:
- saves a `.gdbp` file where you choose,
- keeps a backup copy in the mod's save folder,
- and copies the export to your clipboard.

Send that file to Claude, so the next blueprints use the objects, sizes and colors you actually like.

See `FORMAT.md` for the blueprint language. `examples/` has two test files: `purple-tower.gdbp` and `pixel-heart.gdbp`.
