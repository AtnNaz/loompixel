# Changes

## 0.5.0 – 25 December 2026

- LoomPixel finds new versions on GitHub, once a day at the start or with
  `Help > Check for Updates…`. It downloads one when you agree, compares its checksum,
  installs it when the program closes and starts again. On Linux it opens the page of the
  release. The daily search can be turned off in the preferences
- New licence: the source code may be read, but not changed or published

## 0.4.0 – 25 December 2026

**Weaving**

- Up to 8 warp and 8 weft systems with an order of their threads; compound weaves, double
  cloth, taking a weave apart; back of the cloth and cross-section
- Thread colours taken from the design and shown at the edges of the canvas
- Harness plans: straight, pointed, by hand, selvedges, reserved hooks; look-up both ways;
  export by hooks or by the ends of the cloth
- Long floats repaired by binding points, with separate limits for the back; single lift
  marks changed by hand
- Weave generator (first pick and step); WIF files are read
- Pile carpets with frames, dead yarn, face to face, cut pile and loops, creel list
- Frames taken from the design in stripes of a given width; similar yarns joined
- Yarn library, yarns measured and turned into textures from scans

**Simulation, production, reports**

- The simulation can show what is really woven: all thread systems, yarns, frames, heights
- Yarn consumption with the tufts and the dead yarn of the frames, also in reports and Excel

**Drawing**

- Colour reduction to clearly different colours, for scans of carpets and cloths
- Protected colours, gradients also with nothing but the given colours, kaleidoscope,
  resizing that keeps borders, resizing with smooth outlines and no new colours

**Other**

- Two examples in the Help menu, ready for the weaving functions: a carpet with frames and
  a double cloth
- History panel (`Window > History`): one click goes back or forward to any step
- Overview panel (`Window > Overview`): the whole design with the part that is visible
- Images with a colour profile such as Adobe RGB, as scanners write them, are converted, so
  that their colours are right
- If the program crashes, the cause and the chain of calls are written to its log, which
  is kept as `loompixel.crash.log`. `Help > Save Logs in One File…` collects all logs
- Simulation and previews stay right when a window is moved to a screen of another scale
- Colours are shown with their names from the palette; windows fit on small screens
- Built-in guide (Help menu) in English and Turkish; names of layers and formulas in Turkish

Projects of older versions open as before. Projects that use the new weaving functions
cannot have their weaving data read by 0.3.1 and older; the design itself opens there.

## 0.3.1 – 24 December 2026

- Zooming with + and −; fixes from the first test on a Windows laptop
