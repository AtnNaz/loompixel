# Weaving with LoomPixel

This guide explains the functions for weaving and carpets in a few words. Commands are written as `Menu > Command`. LoomPixel writes open formats only, none of a loom manufacturer. Try a small sample before you weave.

`Help > Example: Carpet with Frames` and `Help > Example: Double Cloth` open designs that are ready to try. Their densities, weaves and yarns are examples and come from no mill.

## 1. From design to cloth

1. Reduce the colours of the design to those of the yarns with `Colours > Reduce Colours…`. For scans the method **Clearly different colours** suits best: a noisy ground stays one colour, and the colour of a small motif is not lost. If the scanner states its colour profile in the file, such as Adobe RGB, the colours are converted when the file is opened.
2. Enter densities and the colours of warp and weft in the panel of `Textile > Jacquard Data`.
3. Give every colour a weave with `Textile > Assign Weaves to Colours`. You can draw your own in the `Textile > Weave Editor`, or make it with **Make…** from a notation such as “3/1 1/3, step 1”.
4. `Textile > Check Design for Weaving` lists mistakes with their places; click a finding to see it.
5. `Textile > Cloth and Lift Plan Preview` shows the face, the back, the lift plan and a section. Single marks can be changed there by hand.

## 2. Several layers

Warp and weft systems are added on the **Cloth** page of the **Jacquard** panel. The order says which system each thread belongs to: `1 1 2` means two threads of the first system and one of the second.

Compound weaves are made on the **Weaves** page: for every pair of a warp and a weft system you choose which lies above, or that they weave together. There is a button for double cloth. A finished weave can also be divided into its systems.

## 3. Thread colours from the design

`Textile > Thread Colours from the Design…` asks which yarn shows each colour of the design. Every pick takes the yarn that its row needs. `Textile > Show Thread Colours at the Edges` shows the result beside the canvas. The check reports rows that need more yarns than their system has threads.

## 4. Harness plan

`Textile > Harness Plan…` lists the sections of the cloth from left to right: straight, pointed, by hand and selvedge. An order by hand looks like `1-400 399-2 5x3 0`; 0 is an end without a hook. Empty hooks and those with a function of their own have a separate page. Enter an end or a hook to look it up both ways. Plans are saved by name in the library.

## 5. Long floats

`Textile > Repair Long Floats…` takes separate limits for face and back, shows the binding points that it would add, and says what it cannot repair. You can keep colours, work inside the selection only, or choose single floats. It is one step to undo.

## 6. Export and import

`Textile > Export for Weaving…` writes the lift plan as PNG, BMP, CSV, text or WIF. The setting **Columns** chooses the ends of the design, the hooks of the harness or all ends of the cloth. `Textile > Import WIF…` opens drafts of other programs as a weave or as a new design.

## 7. Pile carpets with frames

`Textile > Pile Carpet with Frames…`

1. If the design comes from a scan, press **Join Similar Yarns** first. **Take Frames from the Design…** prepares the sequence of yarns in every frame for the number of frames and the narrowest stripe you allow.
2. Magenta tufts stand where no frame has the right yarn. Click a finding to see its place.
3. On the **Colours** page a colour gets another yarn or frame, cut or loop pile, and a height of its own.
4. In face-to-face weaving the lower carpet is mirrored and all pile is cut.

`Textile > Export Frames and Creel List…` writes the frame of every tuft as a picture and the yarns as a table. The ground weave and the lifts of the pile warps are not calculated; they depend on the machine.

## 8. Yarns

`Textile > Yarn Library and Scan…` keeps yarns with count, twist, diameter and material. With **From a Scan…** open the picture of a yarn on plain paper and draw a rectangle around a piece: the yarn is straightened and made into a texture without a seam, and its mean colour is found, as is its diameter if the resolution is known. The same window says which yarn the threads of the design are made of.

## 9. Simulation

In the window of `Textile > Simulate Carpet or Cloth…` the choices **As woven** use the lift plan, all thread systems and the yarns, or the frames of the carpet. The simulation is made for the eye; it does not calculate shrinkage or wear.

## 10. Yarn consumption

Pile height, yarn in the back, counts and prices are entered in the panel of `Production > Yarn and Production Data`. If the carpet has frames, tufts and dead yarn follow from them; the crimp of the dead yarn has to be entered in the window for the frames. A missing value is never made up; you read what is needed.

## 11. Useful for drawing

- **Protect** in the **Colours** panel keeps drawing off the chosen colour. Several colours can be protected.
- `Design > Fill with Gradient…` mixes pixels of nothing but the colours you give.
- `Image > Resize and Keep Borders…` makes other sizes of a carpet: borders and corners stay, the middle grows by whole repeats.
- In `Image > Resize Design…` the method **Smooth outlines, keeps the colours** enlarges without new colours.
- `Transform > Kaleidoscope…` mirrors a sector of the selection around its middle.

## New versions

LoomPixel looks for a new version once a day when it starts, and whenever you choose `Help > Check for Updates…`. When you agree, it downloads the new version, installs it when the program closes and starts again. The daily search can be turned off in `Edit > Preferences…`.

## If something goes wrong

`Help > Save Logs in One File…` collects the logs of this session, the one before and the last one that crashed in a single text file. It may contain the names of files you opened, but never the designs themselves.
