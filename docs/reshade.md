# ReShade: depth of field, long exposure, screenshots and DNG

The ReShade tab drives ReShade from the free camera. It needs ReShade and CameraTools' own add-on, `CameraToolsReShadeBridge.addon64`, whose source is in `ReShadeBridge/`. Without them, its rows are dimmed and the tab reads "ReShade bridge not found". If the add-on is older or newer than CameraTools, the tab says which version is loaded and which is needed: copy the add-on from the same release as CameraTools into the folder ReShade loads add-ons from. That is `C:\ReShade`, or the folder that `AddonPath` in `ReShade.ini` names, such as `C:\ReShade\reshade-shaders\Addons`.

ReShade effects turns all of ReShade's effects on or off. Turn it on to see the blur while you compose a shot. Every other row and the focus point also work while it is off, which keeps the frame rate up, and a screenshot turns the effects on by itself. A screenshot turns it off afterwards, unless a sphere light needs it; see [Lights](lights.md).

## Depth of field

These rows control one of three depth of field shaders:

- CameraTools' own, the default. It needs only the Enhancements add-on, `CameraToolsEnhancements.addon64`, and no ReShade shader. See [CameraTools' depth of field](#cameratools-depth-of-field).
- [Otis_Inf's Cinematic DOF](https://github.com/FransBouma/OtisFX), `CinematicDOF.fx` (free)
  - Use [my fork](https://github.com/portra400nc/OtisFX) for tilt-shift, physical blur and miniature scale.
- [iMMERSE Depth of Field](https://www.martysmods.com/physical-depth-of-field/), `MartysMods_DEPTHOFFIELD.fx` (paid)

The Shader row picks the one the rows drive, and shows while more than one is available. Only the picked one renders: picking another while the depth of field is on switches it on and the first one off, and if two are switched on in ReShade's overlay, CameraTools switches off the one that is not picked. While ReShade compiles its effects, or if the picked shader is not loaded, the rows are dimmed and the section header says why. CameraTools finds Cinematic DOF and iMMERSE by their techniques, so with ReShade's "Load only enabled effects" option on, a shader has to be enabled in the preset to be found.

### CameraTools' depth of field

CameraTools' depth of field blurs the picture inside the game's own frame, from the game's depth buffer, before the game's bloom and its UI. Bright lights keep their full brightness when they blur, the game's HUD and CameraTools' panel never blur, and the blur shows with ReShade's effects off, so it costs no ReShade frame rate. It works only in the free camera. In a screenshot, it runs after the last ReShade effect that reads the depth buffer, such as RTGI, so those effects light the sharp picture and the saved shot is blurred over them.

The blur follows a real lens: the focal length is the free camera's own, on a full-frame camera, and the aperture and focus distance set how much each distance blurs. Something in front of the focus blurs over what lies behind it, which stays sharp right up to its outline.

| Row | What it does |
|--|--|
| Depth of field | Turns it on or off |
| Focus mode | Focus point focuses on what is under the focus point. Manual distance focuses at the Focus distance. Eyes focuses on the active character's nearer eye. |
| Focus speed | How long the focus takes to settle, from 3 s to Instant. 0.5 s by default. Not in Manual distance, which focuses at once. |
| Focus distance | The distance that is in focus, from 0.3 m to 50 m. Manual distance only. |
| Aperture | f/1 to f/22 in third-stops, f/2.8 by default. A lower number blurs more. |
| Focal length | The free camera's field of view as a full-frame focal length. Moving it zooms the camera, as 1 and 2 do. A longer lens blurs more. |
| Show focus point | Draws the focus point on the picture |
| Focus point X, Focus point Y | Where the focus point is, from -1 at the left and the top to 1 at the right and the bottom. Focus point only. |
| Miniature scale | Blurs the scene as if it were a 1:N model, from Off to 1:500. At 1:100 a house 30 m away blurs like a 30 cm model. |
| Max blur | Caps the blur, from 1 to 8 percent of the picture's height, 3 by default. Raise it for strong blur, and with Miniature scale, or the far blur stops growing. |

The **Bokeh** rows shape each blur disc, in front of the focus and behind it:

| Row | What it does |
|--|--|
| Aperture shape | Round, or 5 to 9 blades |
| Blade roundness | From straight blades at 0 to round at 1. With blades only. |
| Blade rotation | Turns the blades, from 0° to 90°. With blades only. |
| Soap bubble | The light across each disc, from -1 to 1, 0.6 by default. Above 0, discs behind the focus get bright rims and discs in front soft centers, as an over-corrected lens draws them. Below 0 the other way round. 0 lights them evenly. |
| Chromatic aberration | Color fringes on the discs, from 0 to 5. 1 is a real lens's: green behind the focus and purple in front. Higher values exaggerate it. |
| Cat's eye | Cuts discs toward the picture's corners into cat's eyes, as a fast lens does, from 0 to 1 |
| Swirl | Stretches discs around the picture's center toward its corners, the swirly look of Petzval lenses, from 0 to 1 |
| Anamorphic ratio | Squeezes discs into the tall ovals of anamorphic lenses, from 1 (off) to 2 |

The **Highlights** rows bring out small bright things:

| Row | What it does |
|--|--|
| Highlight discs | Draws small bright lights, glints and sky specks as discs of their own, with smooth edges. Off by default. |
| Highlight boost | How much brighter a small light that stands out of its surroundings gets, from 0 to 4, 2 by default. With Highlight discs only. In a lens-sampled screenshot, the strength of the [highlight lift](#lens-sampled-screenshots). |
| Highlight threshold | How much brighter than the picture's average a light must be to count, from 1.5 to 4 times, 2 by default. With Highlight discs only. In a lens-sampled screenshot, how far a light must stand above its surroundings. |
| Bokeh contrast | Lets spots that stand out of their surroundings, such as grass tips and leaf glints, blur into visible discs, from 0 (off) to 1 |

In Eyes mode the focus point sits on the iris of the active character's nearer eye, and the focus reads the eye's surface, so the iris is sharp even close up at f/1.2. It changes eyes only when the other one is 3 cm nearer, so it does not flicker while the character faces the camera. When no eye is on screen, it focuses on the focus point until an eye comes back.

These values are kept in the `[CameraToolsEnhancements]` section of `MelonPreferences.cfg`. The Graphics tab's Highest and Lowest presets leave them alone.

The blur comes from the depth buffer, so things that write no depth, such as glass, water surfaces and particles, blur as whatever lies behind them.

### Lens-sampled screenshots

The **Screenshots** rows pick how a screenshot blurs. Single frame blurs one picture, as the live view does. Lens samples renders the scene from many points across the lens's opening and averages them, as a real lens does. The live view keeps the Single frame blur.

| Row | What it does |
|--|--|
| Method | Single frame or Lens samples |
| Samples | Points across the lens's opening, from 64 to 1024, 256 by default |
| Gap fill | Blurs each point a little so a light's copies merge into one disc. Auto suits the Samples. |
| Bokeh edge softness | Fewer points toward the rim, for softer disc edges, from 0 (off) to 1 |

The Bokeh rows and Miniature scale shape lens-sampled screenshots too. Max blur does not cap them. Each point takes one frame, so 256 samples take about 95 seconds at 3840x2160 on the Steam Deck.

With Highlight discs on, the highlight lift brightens small out-of-focus lights, such as lamps and gold ornaments, before the points are averaged, so they keep their discs. Highlight boost sets its strength and Highlight threshold how far a light must stand above its surroundings. What is in focus never changes.

### Cinematic DOF and iMMERSE

With the fork, Cinematic DOF blurs like a real lens with the set focal length and aperture. CameraTools gives it the camera's near clip, so its distances are real meters.

| Row | What it does |
|--|--|
| Depth of field | Turns the shader on or off |
| Focus mode | Focus point focuses on what is under the focus point. Manual distance focuses at the Focus distance. |
| Focus speed | How long iMMERSE's autofocus takes to settle, from 2 s to Instant. iMMERSE only. |
| Focus distance | The distance that is in focus, from 0.002 at the camera to 1 at infinity. For a second after you change it, iMMERSE paints the plane that is in focus over the picture, and Cinematic DOF shows its blur instead of the picture: blue where it is in focus, red in front and grey behind. Tilt changes show it too. Manual distance only. |
| Aperture | f/0.95 to f/22 in third-stops. A lower number blurs more. |
| Focal length | 10 to 350 mm on a full-frame camera. A longer lens blurs more. |
| Link focal length to field of view | Keeps Focal length and the free camera's field of view in step, so the blur matches the lens that the field of view stands for. Zooming changes the focal length, and the Focal length row zooms. |
| Show focus point | Draws the focus point on the picture. While it is off, the stick and the click do not move the point, and the focus stays where it was. The X and Y rows still move it. |
| Focus point X, Focus point Y | Where the focus point is, from -1 at the left and the top to 1 at the right and the bottom. Focus point only, or Manual distance while Tilt is on. |
| Miniature scale | Blurs the scene as if it were a 1:N model, from Off to 1:500. At 1:100 a house 30 m away blurs like a 30 cm model. Cinematic DOF only. |
| Max blur | Caps the blur, from 1 to 8. Raise it to 3 or more for strong blur, or the blur stops growing close to the focus. Cinematic DOF only. |
| Tilt | Tilts the plane in focus like a tilt-shift lens, from -15° to 15°, off at 0. Positive keeps the ground sharp from near to far, negative gives the miniature look. The plane turns around the focus point. Far away or at a miniature scale, half a degree is already strong. Cinematic DOF only. |
| Tilt direction | Turns the sharp band, from -90° to 90°. 0 is level, 90 and -90 are upright. Cinematic DOF only. |
| Tangential scale, Sagittal scale | Stretch each bokeh disc around the picture's center or toward it. Tangential gives the swirly look of Petzval lenses. 0 leaves the discs round. iMMERSE only. |
| Anamorphic ratio | Squeezes the bokeh into the tall ovals of anamorphic lenses. 1 is off. |

CameraTools saves your changes to ReShade's current preset: when the panel closes, a second after you last moved the focus point or zoomed with the link on, and before a screenshot. ReShade loads its effects again from the preset whenever the window changes size.

### The focus point

In Focus point mode, and with Cinematic DOF in Manual distance while Tilt is on, CameraTools draws the focus point on the screen while the depth of field is on, also while ReShade effects is off: four corner brackets around the square that the shader measures the distance in, and a cross at its middle. Cinematic DOF measures the one pixel under the cross, so its square is small. In Eyes mode the point sits on the iris, and the stick and the click do not move it. Hide UI hides it, and it is never in a screenshot. Move it in one of these ways:

- Hold Back and move the right stick. Back+R3 puts it back in the middle. The camera does not turn while Back is held.
- Free the cursor with Quote ('), close the panel, and click where to focus.
- Change the Focus point X and Focus point Y rows.

The focus point is a position relative to the screen, so it stays on the same part of the picture when the resolution changes. CameraTools keeps Cinematic DOF's mouse-driven auto-focus off, as it would focus on the cursor instead of the focus point.

## Long exposure

Long exposure makes Take screenshot record for a while, as a camera on a tripod does. Water and clouds smooth out, moving characters blur, and lights draw trails. It needs the Enhancements add-on, `CameraToolsEnhancements.addon64`, and no ReShade shader. Without the add-on, the section header reads "Install the Enhancements add-on first" and its rows are hidden.

| Row | What it does |
|--|--|
| Long exposure | Makes Take screenshot record for the shutter time. Off, Take screenshot takes a normal shot. |
| Shutter speed | How long the picture records, from 1/250 s to 120 s: half stops up to 1/8 s, full stops from then |
| ISO | 100 keeps the game's brightness. Each step doubles it. |
| Smoothness | How many game frames each second of shutter time is made of: 60, 120, 240 or 480. More frames make smoother trails and take longer. |

Shutter speed, ISO and Smoothness show only while Long exposure is on. Under Smoothness, the row shows how many frames the shot adds and, after your first long exposure, about how long that takes. The time turns amber past 10 minutes.

The shot runs as any screenshot does, and once the picture has settled it records. While it records, the game moves forward by exactly one step of 1/Smoothness of a second each frame, however long the frame takes to draw. A 2 s shutter at 240 is 480 frames, 2 seconds of game time. On the Steam Deck at 3840x2160 that took about 70 seconds, during which the game runs slowly. Because the steps are always the same, trails stay smooth even at a low frame rate. A paused game runs while it records and is paused again after. The time of day holds still, and ReShade's effects are off while the frames are added, which makes each frame faster.

The Enhancements add-on adds up each frame's light before bloom and the game's tone curve, so bright lights keep their strength as they move, as on a real camera. Each frame also looks through a slightly different point of every pixel, so the shot is always supersampled. When the shutter time is over, the game pauses, ReShade's effects come back on over the average, and the screenshot is saved. Then the game's speed, the pause and the time of day go back to how they were. With Also save DNG on, the shot also saves a DNG, whose EXIF names the shutter time and the ISO.

Nothing of CameraTools is on screen while it records, and the camera holds still. Changing the game speed during the recording cancels the screenshot and puts everything back.

With the depth of field's Method set to Lens samples, each recorded frame also looks through a different point of the lens, so the shot holds both motion blur and lens blur. A short shutter records at least as many frames as Samples, in smaller steps. A 1/60 s portrait at 256 samples took about 85 seconds.

## Screenshots

Take screenshot takes a screenshot through ReShade with one button.

Take screenshot does this:

1. Closes the panel and hides CameraTools' UI.
2. Applies the Highest preset, your own if you saved one, and resolution slot 1, and turns ReShade's effects on.
3. Counts down 3 seconds, if 3-second countdown is on.
4. Waits until the picture has settled, ReShade has compiled its effects at the new size, and the depth of field has had time to focus. CameraTools' own depth of field waits until its focus has held still for half a second, at most 5 seconds; it renders the shot with more samples than the live view, after ReShade's effects that read the depth buffer. In Focus point mode Cinematic DOF and iMMERSE ease their focus toward the point, and start over when the resolution changes. iMMERSE takes up to 2 seconds, depending on its Adjustment Speed setting. Cinematic DOF moves a share of the way each frame, set by its Auto-focus transition speed, so CameraTools waits as long as that takes at 8 frames per second: about 4 seconds at the default speed. The first screenshot at a size can take many seconds.
5. With Long exposure on, records for the shutter time. With Method set to Lens samples, renders the lens's points.
6. Saves the screenshot to ReShade's screenshot folder.
7. Puts the graphics settings, the enhancements and the resolution back as they were, turns ReShade's effects off, opens the panel again, and shows the file's name.

Hide UI (H, or B), opening the settings panel, or leaving the free camera cancels the screenshot and puts everything back. If a wait takes too long, CameraTools gives up, names what it waited for, and puts everything back.

### DNG

Also save DNG makes Take screenshot save a DNG raw file beside the PNG, with the same name, for editing in Lightroom or another raw editor. It needs `CameraToolsEnhancements.addon64`, the add-on that draws the Enhancements.

The DNG holds the picture's light before the game's tone curve, so you have more room to recover highlights and lift shadows, and white balance works as it does on a camera's raw file. It holds:

- The game's picture with the Enhancements, such as ambient light and light shafts.
- CameraTools' depth of field, blurred before the tone curve, so out-of-focus lights keep their brightness.
- The game's bloom and exposure, with the Bloom and Exposure rows of the Enhancements' tone map.
- The lens flare.

It does not hold ReShade's effects, such as RTGI or the blur of Cinematic DOF and iMMERSE, or the tone map's Curve, Saturation, Contrast, Shadows and Highlights rows. You make those choices in the raw editor instead. The PNG is the same with Also save DNG on or off.

The DNG opens with the profile "CameraTools", which applies the game's tone curve, so the picture first looks as it does in the game. The DNG also carries an "Adobe Standard" profile, so Lightroom's Adobe Raw profiles, such as Adobe Color, are in its Profile list. At Exposure 0 they show the picture as bright as the game does, so presets made for camera photos work as they do on a camera's raw files. White balance As Shot is the game's own color.

The DNG stores 16 bits for each color of each pixel, compressed without loss: about 22 MB at 3840x2160. Its EXIF names the focal length and the date. While CameraTools' depth of field is on, it also names the aperture and the focus distance. A long exposure's DNG also names the shutter time and the ISO.

With Supersampling on, or for a long exposure, the DNG gets the full-precision average of all the frames.

The `[CameraToolsReShade]` section of `MelonPreferences.cfg` holds:

| Entry | Default | Description |
|--|--|--|
| `ScreenshotCountdown` | `true` | Count down 3 seconds before the screenshot. The ReShade tab's switch changes it. |
| `ScreenshotSettleSeconds` | `2` | The least time, in seconds, between changing the graphics settings and taking the screenshot, from 0 to 30 |
| `LinkFocalLengthToFov` | `false` | Keep the depth of field's focal length and the free camera's field of view in step. The ReShade tab's switch changes it. |
| `ShowFocusPoint` | `true` | Draw the focus point on the picture in Focus point mode. The ReShade tab's switch changes it. |
| `DepthOfFieldShader` | `CameraTools` | The depth of field the rows drive: `CameraTools`, `MartysMods_DEPTHOFFIELD.fx` or `CinematicDOF.fx`. The Shader row changes it. |
| `MiniatureScale` | `1` | The Miniature scale row's N: 1 (off), 10, 25, 50, 100, 200 or 500. CameraTools' depth of field and Cinematic DOF share it. |
| `LongExposure` | `false` | Take screenshot records for the shutter time. The ReShade tab's switch changes it. |
| `LongExposureShutter` | `8` | The shutter time in seconds, rounded to the nearest stop from 1/250 s to 120 s: half stops up to 1/8 s, full stops from then |
| `LongExposureIso` | `100` | 100, 200, 400, 800 or 1600 |
| `LongExposureSmoothness` | `240` | Game frames for each second of shutter time: 60, 120, 240 or 480 |
| `LongExposureFramesPerSecond` | `0` | Frames the last long exposure added each real second, for the time estimate. CameraTools sets it. |
| `LensSampledScreenshots` | `false` | The Method row: `true` for Lens samples, `false` for Single frame |
| `LensSamples` | `256` | The Samples row: points across the lens's opening, from 1 to 4096 |
| `LensGapFill` | `1` | The Gap fill row, as a multiple of the automatic fill, from 0 (off) to 4 |
| `LensEdgeSoftness` | `0` | The Bokeh edge softness row, from 0 to 1 |
| `ScreenshotDng` | `false` | Also save a DNG beside each screenshot. The ReShade tab's switch changes it. |
