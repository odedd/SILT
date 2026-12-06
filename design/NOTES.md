# SILT raster skin

Use `layout.png` for the composited strip and `concept.png` for the finish. Each reference is 4704 × 1304, or four physical pixels per logical pixel. The HTML and standalone SVGs preserve the original layout and overlay geometry. In tokens.json use **rasterPalette** for paint over images and **assets** for placement. The earlier palette describes the vector reference.

## Compositing in JUCE

1. Paint panel_bg over the window, then header_bg, module_bg or tab_bg, and drawer_bg in their listed rectangles. Load PNGs once and draw at logical bounds with high-quality resampling. The matte chassis and both reference images are opaque RGB. All remaining PNGs have straight file alpha. Let the JUCE decoder handle premultiplication.
2. Place logo at the header origin specified in the manifest. Use display_bg for recessed readouts, selector_bg beneath an equal-width row of options, selector_thumb behind the selected label, button_up/down for momentaries and switch_a/b for left/right. Put switch labels above the switch, clear of its thumb. Buttons use dark ink on ivory. Segments use light ink on graphite and dark ink on the selected cap.
3. Blit each knob into its whole **dial square**, including the transparent margin. All three bodies occupy 704 of 1024 pixels across, centred at (512,512). In the 96-unit dial this puts the body edge at radius 33. Value and ghost centre-lines sit 6 and 12 units beyond that edge. Draw the pointer, arcs and end dot after the bitmap, using the angle convention below. Keep the bitmap stationary.
4. Place light_on/off at each module's bypass target. Use ceiling_on/off only for the output meter's shaping indicator. Draw the VU needle in dark petrol over meter_vu_bg. Draw GR, peak, RMS and hold inside meter_bar_bg. Draw all labels and numbers live, clear of the brass trim. The rasterPalette contrast entries give the lowest ratio sampled over the central writing area of each surface at 100 logical samples per axis.
5. For bypass, first paint the complete module, then blend its surface and control bodies 65% toward their luminance and shade them with 12% black. Use the off lens, suppress the coloured value and ghost arcs, and draw a diagonal slash over the lens. Draw labels, base value and a neutral pointer last at full opacity. Keep the lamp's independent hit target. Render gain-reduction and peak indicators from the actual telemetry.
6. State variants share a canvas, alpha silhouette and exterior rim pixels. Swap them at the same coordinates. For other drawer switches use widths up to 160 logical pixels. For 75%, 100% and 150%, scale positions and dimensions together. At 150% on a 2× display the output uses three device pixels per logical pixel.

Production images were generated individually with the built-in image generator, then alpha-trimmed, registered and resampled to their delivery canvases. The widest surfaces are enlarged from smaller generation canvases. The material direction was straight-on petrol enamel and warm ivory phenolic with fine wear, graphite discs, brass-rimmed glass and top-left lighting. Body prompts specified blank faces, with SILT lettering reserved for the logo.

## Strip grid

| State | Window | Card top | INPUT | NOISE | DRIVE | TONE | SQUASH | CRUSH | WOBBLE | SPEAKER | OUTPUT |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| Compact | 924 × 326 | 84 | 4 | 50 | 180 | 310 | 440 | 486 | 532 | 662 | 792 |
| Strip | 1176 × 326 | 84 | 4 | 134 | 264 | 394 | 524 | 654 | 784 | 914 | 1044 |
| Open example | 1176 × 504 | 134 | 4 | 134 | 264 | 394 | 524 | 654 | 784 | 914 | 1044 |

All cards are 230 high. Tabs are 44 wide and faces 128 wide, with 2 between neighbours. Expanding a tab adds 84 to the window width and shifts following modules right. Click the module title again to expose all faces. Click a face’s bottom handle to open its inspector below the row. Keep the handle's hit area at least 44 × 24. Inspectors occupy a shared 124-high shelf with a 2-pixel top gutter. A single inspector fills the shelf. The illustrated pair starts at (4,366) and (578,366), widths 572 and 594. Keep inspectors in signal order. If another inspector would crowd the controls, scroll the shelf horizontally. Render unfolds from the header at (4,84), width W−8 and height 48, pushing the strip down by 50. The SVGs in the HTML give individual control placements.

## Dials and states

Use a 96-square dial coordinate system centred at (48,48). In screen space the start angle is 135° clockwise from right. Sweep clockwise 270° to 405°. In JUCE rotary coordinates measured clockwise from up these endpoints are 225° and 495°. Scale uniformly for 36-square drawer and 76-square AGE controls. The face radius is 33, inner disc 28, pointer from radius 14 to 29 with round caps. Base track radius 39, width 3, value width 4. Draw a radius-45 arc of width 2 from base to bounded effective position with a 2.5-radius dot at the effective end. Omit at equality or exclusion. Use the parameter's normalised dial mapping for both positions, including decreasing frequency ranges. Apply this to Thin in its drawer when moved. Readouts and pointers always show the stored base. The plates use illustrative offsets for Dusty Rhodes at AGE 58, KEYS. Rate has no offset at this AGE.

Hover outlines the hit area with a 1.5-pixel contrasting border. Vertical drag changes the base, Shift gives fine adjustment. Show base and effective values with units in the drag tooltip. Right-click an affected control to include/exclude its module from AGE. For bypass, use the raster dimming treatment described above. Use the same desaturated treatment on disabled controls with a dash for an unavailable value. Keep readable text fully opaque. A focused control gets a 2-pixel inset outline in primary ink on light surfaces or mint on dark. Momentaries invert while held. Use adjacent cells with the selected cell filled for switches and selectors.

## Labels and controls

Faces show module title and bypass above the dial, base value then parameter name below it. NOISE also shows Entry, DRIVE shows Circuit and SPEAKER shows Driver. INPUT carries the 300 ms VU. SQUASH carries a right-anchored GR ladder. OUTPUT stacks peak with hold above RMS, plus a CEIL lamp for shaping over 0.5 dB. Tabs retain the base value and lamp, with the name rotated. The compact frame exposes six face dials plus AGE and Profile. Preset name opens Source / Medium banks and user save/load. Arrows step presets. A/B selects a slot, with directional copy in its context menu.

| Drawer | Controls in reading order |
|---|---|
| INPUT | Calibration (dBFS RMS), Invert L, Invert R |
| NOISE | Hiss, Crackle, Hum, Hum 50/60 Hz, Follow, Entry ON TAPE / OVER |
| DRIVE | Circuit TAPE / 4-TRACK |
| TONE | Thin, Peak, Tilt |
| SQUASH | Speed, Mix, Thump, Position HERE / BEFORE DRIVE |
| CRUSH | Bits, Filter RAW / VINTAGE |
| WOBBLE | Wow / Flutter, Speed, Azimuth, Random, Depth, Length, Drop Now |
| SPEAKER | Voicing PHONE / RADIO / TV / PA HORN, Breakup, Driver MONO / STEREO |
| OUTPUT | Trim, Ceiling level, Ceiling OFF / ON, Match and editable gain, Delta, Mono audition |
| Render | Seed and Reroll, signed Slip in seconds to three decimals, Quality STANDARD / HIGH |

Match measures on click. Show progress in its value field, then the held gain. On timeout use “no signal: play audio” in a status tooltip. Double-click gain to reset. Keep mono-only unavailable controls labelled. Render quality belongs to the instance. Preset and slot changes recall the profile.
