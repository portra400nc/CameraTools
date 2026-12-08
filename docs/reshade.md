# ReShade: depth of field, long exposure, screenshots and DNG

The ReShade tab drives ReShade from the free camera. It needs ReShade and CameraTools' add-on `CameraToolsReShadeBridge.addon64`, whose source is in `addons/ReShadeBridge/`. Without them, the rows are dimmed and the tab reads "ReShade bridge not found". If the add-on's version does not match CameraTools, the tab names the version it needs. Copy the add-on from the same release into the folder ReShade loads add-ons from: `C:\ReShade`, or the folder that `AddonPath` in `ReShade.ini` names.

**ReShade effects** turns all of ReShade's effects on or off. Turn it on to preview the blur. Every other row works with it off, which keeps the frame rate up. A screenshot turns the effects on, and off again afterwards unless a sphere light needs them (see [Lights](lights.md)).

## Depth of field

The **Shader** row picks the depth of field shader that the rows drive. It shows only while more than one shader is available.

- **CameraTools' own** (default). Needs only the Enhancements add-on, `CameraToolsEnhancements.addon64`.
- [Otis_Inf's Cinematic DOF](https://github.com/FransBouma/OtisFX), `CinematicDOF.fx` (free). [My fork](https://github.com/portra400nc/OtisFX) adds tilt-shift, physical blur and miniature scale.
- [iMMERSE Depth of Field](https://www.martysmods.com/physical-depth-of-field/), `MartysMods_DEPTHOFFIELD.fx` (paid).

Only the picked shader renders. CameraTools switches the others off. While ReShade compiles, or if the picked shader is not loaded, the rows are dimmed and the section header says why. With ReShade's "Load only enabled effects" on, enable Cinematic DOF or iMMERSE in the preset, or CameraTools cannot find it.

### CameraTools' depth of field

It blurs inside the game's own frame, from the depth buffer, before the game's bloom and UI. It works only in the free camera.

- Bright lights keep their full brightness when they blur.
- The HUD and CameraTools' panel never blur.
- It shows with ReShade's effects off, so it costs no ReShade frame rate.
- In a screenshot it runs after ReShade effects that read depth, such as RTGI, so they light the sharp picture.
- It blurs like a full-frame lens at the free camera's focal length. A near object blurs over the background, which stays sharp up to its outline.
- Things that write no depth, such as glass, water surfaces and particles, blur like whatever lies behind them.

| Row | What it does |
|--|--|
| Depth of field | On or off |
| Focus mode | **Focus point**: what is under the focus point. **Manual distance**: the Focus distance. **Eyes**: the iris of the active character's nearer eye. |
| Focus speed | Time for the focus to settle, 3 s to Instant, 0.5 s by default. Not in Manual distance. |
| Focus distance | 0.3 m to 50 m. Manual distance only. |
| Aperture | f/1 to f/22 in third-stops, f/2.8 by default. Lower blurs more. |
| Focal length | The field of view as a full-frame focal length. Moving it zooms, like 1 and 2. Longer blurs more. |
| Show focus point | Draws the focus point |
| Focus point X, Y | -1 (left, top) to 1 (right, bottom). Focus point only. |
| Miniature scale | Blurs the scene like a 1:N model, Off to 1:500. At 1:100 a house 30 m away blurs like a 30 cm model. |
| Max blur | Caps the blur at 1 to 8% of the picture's height, 3 by default. Raise it for strong blur and with Miniature scale. |

In Eyes mode, the iris stays sharp even close up at f/1.2. The focus switches eyes only when the other eye is 3 cm nearer, so it does not flicker. When no eye is on screen, it uses the focus point.

**Bokeh** rows shape each blur disc:

| Row | What it does |
|--|--|
| Aperture shape | Round, or 5 to 9 blades |
| Blade roundness | 0 (straight) to 1 (round). Blades only. |
| Blade rotation | 0° to 90°. Blades only. |
| Soap bubble | -1 to 1, 0.6 by default. Above 0, discs behind the focus get bright rims and discs in front soft centers. Below 0, the reverse. 0 is even. |
| Chromatic aberration | 0 to 5. 1 is a real lens: green fringes behind the focus, purple in front. |
| Cat's eye | 0 to 1. Cuts discs toward the corners into cat's eyes, as fast lenses do. |
| Swirl | 0 to 1. Stretches discs around the center, like a Petzval lens. |
| Anamorphic ratio | 1 (off) to 2. Squeezes discs into tall ovals. |

**Highlights** rows bring out small bright things:

| Row | What it does |
|--|--|
| Highlight discs | Draws small lights, glints and sky specks as discs of their own. Off by default. |
| Highlight boost | 0 to 4, 2 by default. How much brighter a standout light gets. With Highlight discs only. |
| Highlight threshold | 1.5 to 4 times the picture's average, 2 by default. How bright a light must be to count. With Highlight discs only. |
| Bokeh contrast | 0 (off) to 1. Lets standout spots, such as grass tips and leaf glints, blur into visible discs. |

These settings are stored in the `[CameraToolsEnhancements]` section of `MelonPreferences.cfg`. The Graphics tab's Highest and Lowest presets leave them alone.

### Lens-sampled screenshots

The **Screenshots** rows pick how a screenshot blurs. The live view always uses Single frame.

| Row | What it does |
|--|--|
| Method | **Single frame** blurs one picture, like the live view. **Lens samples** renders from many points across the lens's opening and averages them, as a real lens does. |
| Samples | 64 to 1024 points, 256 by default. 256 take about 95 s at 3840x2160 on the Steam Deck. |
| Gap fill | Blurs each point a little so the copies of a light merge into one disc. Auto suits the Samples. |
| Bokeh edge softness | 0 (off) to 1. Fewer points toward the rim, for softer disc edges. |

The Bokeh rows and Miniature scale apply. Max blur does not. With Highlight discs on, small out-of-focus lights are brightened before the average so they keep their discs. Highlight boost sets how much, and Highlight threshold how far a light must stand out from its surroundings. What is in focus never changes.

### Cinematic DOF and iMMERSE

With the fork, Cinematic DOF blurs like a real lens at the set focal length and aperture, in real meters.

| Row | What it does |
|--|--|
| Depth of field | Turns the shader on or off |
| Focus mode | **Focus point** or **Manual distance** |
| Focus speed | 2 s to Instant. iMMERSE only. |
| Focus distance | 0.002 (at the camera) to 1 (infinity). For a second after a change, both shaders show the plane in focus. Cinematic DOF colors it blue in focus, red in front and gray behind. Changing Tilt shows it too. Manual distance only. |
| Aperture | f/0.95 to f/22 in third-stops |
| Focal length | 10 to 350 mm, full frame |
| Link focal length to field of view | Zooming changes the focal length and the Focal length row zooms, so the blur matches the lens. |
| Show focus point | Draws the focus point. While it is off, only the X and Y rows move it. |
| Focus point X, Y | -1 (left, top) to 1 (right, bottom). Focus point, or Manual distance with Tilt on. |
| Miniature scale | As above. Cinematic DOF only. |
| Max blur | 1 to 8. Raise to 3 or more for strong blur. Cinematic DOF only. |
| Tilt | -15° to 15°, off at 0. Tilts the plane in focus around the focus point. Positive keeps the ground sharp from near to far, negative gives the miniature look. Half a degree is strong far away. Cinematic DOF only. |
| Tilt direction | -90° to 90°. 0 is a level band, ±90 upright. Cinematic DOF only. |
| Tangential scale, Sagittal scale | Stretch discs around the center or toward it. Tangential gives the Petzval swirl. iMMERSE only. |
| Anamorphic ratio | 1 (off) and up. Squeezes discs into tall ovals. |

CameraTools saves changes to ReShade's current preset when the panel closes, a second after the focus point or a linked zoom last moved, and before a screenshot.

### The focus point

The focus point shows in Focus point mode, and with Cinematic DOF in Manual distance with Tilt on. Corner brackets mark the area the shader measures, and a cross marks its middle. It shows even with ReShade effects off, and is never in a screenshot. Hide UI hides it. Move it in any of these ways:

- Hold Back and move the right stick. Back+R3 centers it.
- Free the cursor with Quote ('), close the panel and click.
- Change the Focus point X and Y rows.

In Eyes mode it sits on the iris and does not move. CameraTools keeps Cinematic DOF's mouse auto-focus off.

## Long exposure

Long exposure makes Take screenshot record for the shutter time, like a camera on a tripod: water and clouds smooth out, moving things blur and lights draw trails. It needs the Enhancements add-on. Without it, the section header reads "Install the Enhancements add-on first".

| Row | What it does |
|--|--|
| Long exposure | On: Take screenshot records. Off: a normal shot. |
| Shutter speed | 1/250 s to 120 s, in half stops up to 1/8 s and full stops after |
| ISO | 100 keeps the game's brightness. Each step doubles it. |
| Smoothness | Game frames per second of shutter time: 60, 120, 240 or 480. More is smoother and slower. |

Under Smoothness, the row shows the number of frames and, after your first long exposure, an estimated time. It turns amber past 10 minutes.

- The game advances exactly 1/Smoothness s each frame, however long the frame takes, so trails stay smooth. A 2 s shutter at 240 is 480 frames, about 70 s at 3840x2160 on the Steam Deck.
- Light is added up before bloom and the tone curve, so moving lights keep their strength. Every frame is also jittered, so the shot is always supersampled.
- A paused game runs while it records. Time of day holds still, and ReShade's effects stay off until the end. Afterwards the speed, pause and time of day go back to how they were.
- With Lens samples on, each frame also uses a different point of the lens, for motion and lens blur together. A 1/60 s portrait at 256 samples took about 85 s.
- Changing the game speed while it records cancels the shot.

## Screenshots

Take screenshot takes a screenshot through ReShade with one button:

1. Closes the panel and hides CameraTools' UI.
2. Applies the Highest preset (yours, if saved) and resolution slot 1, and turns ReShade's effects on.
3. Counts down 3 seconds, if the countdown is on.
4. Waits until the picture settles, ReShade has compiled its effects at the new size, and the focus has settled. The first shot at a new size can take many seconds.
5. Records the long exposure or renders the lens samples, if they are on.
6. Saves to ReShade's screenshot folder.
7. Puts settings, enhancements and resolution back, turns the effects off, reopens the panel and shows the file name.

Hide UI (H or B), opening the settings panel or leaving the free camera cancels the shot. A wait that takes too long gives up, names what it waited for, and puts everything back.

### DNG

**Also save DNG** saves a DNG raw file beside the PNG, with the same name, for Lightroom or another raw editor. It needs the Enhancements add-on.

The DNG holds the light before the game's tone curve, so highlights and shadows have room to recover and white balance works as on a camera raw. It includes the Enhancements, CameraTools' depth of field, the game's bloom and exposure (with the tone map's Bloom and Exposure rows) and the lens flare. It leaves out ReShade's effects, such as RTGI or the blur of Cinematic DOF and iMMERSE, and the tone map's Curve, Saturation, Contrast, Shadows and Highlights rows. The PNG is the same either way.

Pick a look in Lightroom's Profile browser:

| Profile | Look |
|--|--|
| CameraTools Standard | The game's tone curve. The DNG opens with it. |
| CameraTools AgX | Blender's AgX. Flatter, and bright colors fade smoothly to white. |
| CameraTools AgX Punchy | AgX with Blender's Punchy look: more contrast and saturation |
| Adobe Standard | Makes Adobe's raw profiles, such as Adobe Color, appear. At Exposure 0 they match the game's brightness, so camera presets work as on a camera raw. |

White balance As Shot is the game's own color. The file is 16-bit, losslessly compressed, about 22 MB at 3840x2160. EXIF holds the focal length and date. It also holds the aperture and focus distance while CameraTools' depth of field is on, and the shutter time and ISO for a long exposure. With Supersampling or Long exposure, the DNG holds the full-precision average of all frames.

## Preferences

The `[CameraToolsReShade]` section of `MelonPreferences.cfg`:

| Entry | Default | Description |
|--|--|--|
| `ScreenshotCountdown` | `true` | 3-second countdown before the screenshot |
| `ScreenshotSettleSeconds` | `2` | Least seconds between changing the graphics settings and the shot, 0 to 30 |
| `LinkFocalLengthToFov` | `false` | Link focal length to field of view |
| `ShowFocusPoint` | `true` | Show focus point |
| `DepthOfFieldShader` | `CameraTools` | `CameraTools`, `MartysMods_DEPTHOFFIELD.fx` or `CinematicDOF.fx` |
| `MiniatureScale` | `1` | 1 (off), 10, 25, 50, 100, 200 or 500 |
| `LongExposure` | `false` | Long exposure |
| `LongExposureShutter` | `8` | Shutter time in seconds, rounded to the nearest step |
| `LongExposureIso` | `100` | 100, 200, 400, 800 or 1600 |
| `LongExposureSmoothness` | `240` | 60, 120, 240 or 480 |
| `LongExposureFramesPerSecond` | `0` | Set by CameraTools for the time estimate |
| `LensSampledScreenshots` | `false` | Method: `true` for Lens samples |
| `LensSamples` | `256` | Samples, 1 to 4096 |
| `LensGapFill` | `1` | Gap fill as a multiple of Auto, 0 (off) to 4 |
| `LensEdgeSoftness` | `0` | Bokeh edge softness, 0 to 1 |
| `ScreenshotDng` | `false` | Also save DNG |
