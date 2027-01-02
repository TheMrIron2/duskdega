# Duskdega and F-Zero GX on PS3

Source review of the local Duskdega and fzgx-ps3 working trees based on
3d1e58c and ba10a80c2, respectively. F-Zero paths below are relative to that
checkout. The game sources referenced here are from [Dusklight at the setup
pin](https://github.com/TwilitRealm/dusklight/tree/77705f8/src/d).
The console log supplied after the boot fixes confirms the mid-40s title
result in a sustained stretch of the demo. This run provides heartbeat
windows and flip histograms. The on-console recorder has since captured
per-present timings at 1080p. A matched 720p trace and visual captures are
still pending.

## 1. Measure the title sequence first

### Cause of the dip

The mid-40s stretch is limited by the RSX. In the console logs
(`perf 13–19` and `120–126`) every picture there takes 17.9–20.9 ms
against a 16.68 ms refresh. The title logo accounts for 4.24 ms of each.
Its model was drawn in every picture of the ride, although all six layers
have alpha 0 until `titlelogo.brk/.bpk` start playing. `daTitle_c::Draw`
now leaves it out until then. Taking that time out of the logged pictures
gives an average of 15.9 ms and a maximum of 16.7 ms in the heaviest
window, with the heat-haze particles (4–5 ms) the largest stage left. A
console run has to confirm the frame rate.

The howling wolf at the end holds 58.5 fps for another reason. The main
thread needs 34.1 ms per game frame there while the graphics thread
waits for it. An RPCS3 profile puts most of its own work in the
real-time shadow set-up (`shadow: real set`).

The most consequential difference is how frames reach the display. Duskdega
can paint once at 30 Hz and have the RSX draw twice, using the Twin SPU to
produce the intermediate command stream. This saves CPU work but still pays
for two pictures on the GPU. Three things can confound a comparison.

* A failed direct display copy stops Twin and clears readiness
  (`ps3/rsx_backend.c:5795`). Switching only internal resolution can change
  the interpolation path. Compare matching internal/output pairs first.
* `ps3/debug_menu.cpp:856–889,1339–1366` holds conventional interpolation at
  30 during scene changes and for 120 subsequent updates. Twin needs 30
  readiness increments to engage. The half-second FPS counter counts
  presents. A window split evenly between 30 and 60 reads 45. A sustained
  45 in steady playback would need another explanation.
* `bench 1` and `gputest` disable interpolation. They isolate work but cannot
  validate the reported experience. The controller recorder starts after a
  scene change. Use a fixed no-input title sequence for this case.

### Reproduction on hardware

The first trace build aborted on console when Aurora requested 16 MiB
of ARAM from the runtime heap. The build that reserved ARAM with MEM1
then ran out of runtime memory during RSX startup. The fixed graphics
buffers alone require about 25 MiB. The current build reserves 48 MiB
for the runtime heap and other system allocations in addition to ARAM.
It logs free system and runtime heap memory before RSX and FIFO startup.
The console booted this build, ran the title demo and reached file
select. The log shows a 101 MiB game arena, 16 MiB ARAM, the culling arena
and GP FIFO both initialized, and 23,400 KiB of system memory free just
before the FIFO. The five 20-second memory samples all report 9,768 KiB
free. The game shut down cleanly to the XMB.

#### First console run at 1080/1080

V-sync and Twin were enabled. The log reports six direct scanout buffers
and successful mapping of the Twin streams. `perf 14–18`, five consecutive
roughly two-second windows on `F_SP102` room 0, ran at 46.3–49.6 fps while
scene hold was off. The hardware flip histogram counts 119 pictures held
for two refreshes and 367 held for one across those windows. Every recorded
Twin frame was doubled. The heartbeat shows no missing history, incomplete
frames, buffer failures or SPU errors in those five windows.

Game frame rate fell to 23.1–24.8 Hz. The GP thread spent 28.2–31.2% of
wall time waiting for the RSX and 1.5–1.6% waiting for the main thread.
The main-thread logic counter reached 36.9–39.7 ms per frame, but measures
wall time inside the game call, including any waits. These counters point
to RSX work or synchronization as the first area to measure. Stage timings
are needed to distinguish them. File select settled at 59.9 fps in
`perf 42–50`; the loading window at `perf 40` was 56.4 fps.

#### Controlled follow-up

On the console, open SELECT and set Frame rate to 60 fps, V-sync to On,
and Internal res and Output res to the same height. Under Capture, choose
Present trace. Use Left/Right for Flips + GPU or Flips only, then press
Cross to start. The overlay closes and recording begins half a second
later. After three title loops, press SELECT to stop and save, or let
the recorder stop at 18,000 completed flips. Copy `presenttrace-*.csv`
and `log.txt` from `/dev_hdd0/game/DUSK00001/` before restarting. Use a
fresh title sequence for the next resolution and compare the same cuts.

#### On-console trace at 1080/1080

The saved trace covers 7,417 flips, including the transition to the
movie stage and the black screen that followed. Seconds 2–79 stay in
the rendered title demo with scene hold off. All 4,438 flips in that
window use direct scanout. Twin produces 2,219 intermediate pictures and
the display repeats an estimated 178 refreshes. The median flip interval
is 16.685 ms, p95 is 16.839 ms, and p99 is 33.378 ms. Use only the
rendered section for comparison with the earlier performance run.

The log records two transitions to `S_MV000` where the movie player
reports a failed THP initialization. The PS3 build was linking a stub.
The replacement links Aurora's THP video and audio decoders. A host test
decoded all 3,778 frames of the 608×448, 29.97 fps title movie and read
its 32 kHz audio from the USA disc image. The next console run completed
four movie transitions and returned to the title screen each time.

#### Movie cadence and SPE work

At 1080/1080, seconds 89–198 of `presenttrace-132568593920.csv` sit inside
the first movie. The trace has 6,533 flips and no estimated repeated
refreshes in that interval. Movie motion was visibly choppy on console.
The flip log measures TV refresh cadence. It cannot count distinct
decoded movie pictures, because Twin can flip twice from the same
game frame and the movie player can draw its last decoded picture again.

In steady movie playback, the log reports no triangle culling, matrix,
or general jobs. Audio takes about 5,300 µs/s on its SPE, and Twin
reports about 63 µs per game frame. The vertex worker still receives
about two jobs per game frame. The older log counts those jobs without
timing them. In the first rendered title pass (`perf 5–43`), culling's
median window processes about 22,700 triangles per frame, keeps 15%,
and takes 5.2 ms per frame, roughly 15% of one SPE at 29.4 game
frames/s. Its net effect on frame time still needs an on/off comparison.
Use SELECT → Capture → Tri culling and compare the same rendered title
cuts with All cached lists and Off. The culling line also measures how
often the graphics thread reaches a flush before the culling worker
finishes, and how long it waits.

The heartbeat reports work time and completed jobs for all six SPEs.
Work time includes transfers inside jobs and excludes idle polling.
The THP line reports unique pictures drawn, skipped source frames, empty
video requests, and mean/maximum times for disc reads, PPU and SPE video
decoding, audio decoding, and the GX movie draw. The experimental decoder
shares the matrix worker and writes 16-line strips of GX I8 luma and
chroma tiles. The host strip decoder matched the previous decoder byte
for byte on all 3,778 frames. The largest compressed picture was 40,836
bytes, within the SPE worker's 96 KiB input limit.

Use unique pictures/s and empty requests to judge motion, and the decoder
and disc timings to locate stalls. The movie's source rate is 29.97 fps,
or 33.37 ms per picture.

The first PPU instrumented run measured a median of 20.0 new pictures/s
and a median window-average decode time of 44.17 ms over `perf 46–104`.
It counted 1,166 skipped source pictures and 1,165 requests with no
decoded picture ready. The median window-average disc read was 1.42 ms.
The SPE run stalled preparing the first movie picture. The safety
thread exited to the XMB before the second trace could be saved. The
12,304-flip CSV from the first PPU run was still present.

The engine log covers the rendered title even though the second CSV was
never saved. The 36 steady windows on each pass had median rates of
58.75 fps with culling and 58.5 fps with culling off (`perf 7–42` and
`114–149`). The comparable heavier stretch (`perf 13–19` and `120–126`)
had medians of 49.3 and 46.5 fps. The graphics thread recorded no waits
for culling in that stretch. Keep culling enabled while comparing movie
decoders and repeat the rendered-title comparison before changing its
default.

The retry uses persistent, aligned DMA buffers and waits at most 150 ms
for a movie job. A timeout reports the last completed SPE step and any
queued exception, disables new work for that worker, and decodes the
movie on the PPU. A normal XMB exit saves any active trace, and a filename collision
gets a numeric suffix.

The console retry completed 45 comparable playback windows on the
single-SPE decoder with no fallback. Both runs had a median of 20 new
pictures/s. The median window-average decode time was 43.8 ms on the PPU
and 41.3 ms on the SPE. The matrix/movie worker used 78% of an SPE in the
median window, and culling submitted zero jobs during either sample.

Movie playback keeps two independent source frames in flight, on two of
the shared SPEs (see [SPE job queues](#spe-job-queues)). Results retire in
disc order. Unsupported inputs and worker errors still use the PPU
fallback. The `THP workers` log line reports the completed jobs and service time
of each of the two, while `THP` reports new pictures drawn and empty
requests.

The two-SPE console run reached a median of 29.9 new pictures/s over
`perf 46–105`, with about 30 decoded jobs per two-second window on each
worker. The workers kept decoding at the source rate during `perf 73–82`,
but the player drew no new pictures in those ten windows. The previous
playback logic lowered its decode count on an empty request, causing the
producer to discard subsequent frames even as both SPEs kept up. The
revised path selects from the decoded queue against the audio frame
number. It discards a late picture only when a newer decoded picture is
already available and due. The console cadence test decoded all 3,778
pictures on the two SPEs, with no skipped pictures, empty requests, or
PPU fallback in `perf 44–108`. The 62 steady windows held 29.5–30.0 new
pictures/s and the movie returned to the title.

#### SPE job queues

Audio mixing and vertex conversion each have an SPE of their own. The
other four belong to libspumars (PSL1GHT, pinned in `tools/setup.sh`),
which runs three job queues on them:

| Queue | Jobs | SPEs at most |
| --- | --- | --- |
| short | matrices, culling, particles, grass | 4 |
| twin | the in-between picture, one after the other | 1 |
| movie | THP pictures | 2 |

Before, each kind of job had an SPE that did nothing else. Now an SPE
that finishes one job takes the next of any kind, so jobs of one kind
run side by side and a new kind needs no SPE of its own.

- `ps3/spujob.c` still numbers the jobs of each of our queues. A number
  counts as done once all before it are done too, in whichever order
  they ran, so the callers did not change.
- Each kind is a program of its own (`ps3_add_job` in
  `ps3/CMakeLists.txt`). Its variables are cleared before each run. What
  must last goes to main memory, as the twin's `twin_state` does. Large
  buffers that need no clearing go in the scratch area, as the culling's
  do.
- A job has about 232 KB of local store for program, buffers and stack.
- The mixer stays outside the queues: a long job could hold it up.
- `perf`: `SPE work` ends with the PPU time spent handing out jobs.

#### Title music after Restart

SELECT → Restart can bring back the rendered intro with effects audible
and music silent. JAudio ended the stream without closing its DVD file.
The PS3 DVD layer keys open files by `DVDFileInfo` address and rejects a
second open when the stream pool reuses that address. The restart test
build closes the file before JAudio can recycle the stream object. Test
from an audible intro, use Restart, and check that the music starts again.
The two-SPE run reopened DVD entry 127 at the original file-info address
after a natural title loop. The menu Restart case still needs confirmation.

#### Remote capture

For remote capture, use the lab workflow below.

1. Use the same game revision and save state. To enable the lab, place
   a text file containing `job=title` at `/dev_hdd0/tmp/ps3lab/job.cfg`
   before launch. Keep the SELECT overlay closed and start a fresh title
   sequence for each capture. Run one of these commands from the PC
   before leaving the game idle for the title demo. Replace `PS3_IP`
   with the console's address and use `--port` if it differs from 40404.

   ```sh
   python tools/capture-title.py PS3_IP --height 1080 --gpu-profile
   python tools/capture-title.py PS3_IP --height 720 --gpu-profile
   ```

2. The runner requests matching internal and output resolutions,
   confirms the mode in lab status, and starts a trace of up to 18,000
   flips. There is no controller input from the runner. Press Ctrl+C
   after the third loop to save early, or use `--seconds` for a timed
   run. Copy the CSV from the path printed by the console. The matching
   lab log is in `build-ps3-title-runs/`. Compare the same camera cuts
   and separate first boot, transitions and steady playback. Repeat
   without `--gpu-profile` to quantify profiling overhead. In a separate
   profiling run, use `gpudraws <stage substring>` to inspect one stage.
3. Repeat 1080/1080 with `--no-twin`. If GPU time falls strongly with
   pixels, rank passes by milliseconds. Try `--native-copies` for one
   run and omit it to restore scaled copies. Test cloud
   compositing or bloom merging individually only if those stages dominate.
   If GPU time is low, inspect CPU stalls and Twin submission before touching
   materials. Compare identical screenshots for every quality tradeoff.
4. Repeat successful changes in Faron Woods, Upper Zora's River and Goron
   Mines. Include pause/map transitions and heat haze. Publish sustained
   frame-time distributions alongside the README's 60 fps target.

### Reading the trace

The CSV joins the renderer's queued presents to the RSX flip callbacks by
flip number. Times are microseconds since capture began. Blank submission or
completion fields can occur at the capture boundaries or if the device has
to resynchronize its flip counters. Each submission records the GX frame,
picture type, direct scanout, V-sync, scene hold, and Twin enabled, ready and
wanted flags. Picture kind 1 is intermediate and 2 is original.

For original pictures, Twin reason −2 is the first Twin picture and −1 is a
conventional present. Reason 0 means an intermediate was submitted. Reasons
1–5 indicate no prior history, incomplete frame, broken command stream, no
scan buffer, or SPU submission failure, respectively. Asynchronous SPU job
failures still appear in the heartbeat.

Use the same camera cuts to select the time bounds for each segment. For
example, to summarize from second 12 up to second 35:

```sh
python tools/summarize-present-trace.py presenttrace-123.csv --from-s 12 --to-s 35
```

The report uses completed flip intervals for median, p95 and p99. Its
repeated-refresh estimate applies to intervals with V-sync metadata at both
ends. It includes deliberate 30 fps holds when measured against a roughly
16.67 ms refresh. Use the scene-hold flag and the matched scanout, Twin and
picture-type counts to interpret those intervals. Use `--hz` for a display
that runs at a different refresh rate. The game tick target is 33.33 ms.

F-Zero's strongest transferable practice is its repeatable workload and
per-effect accounting. See `docs/native-design.md` and `ps3/os/bench.c`.
Its Sand Ocean investigation isolated a few huge blended sprites, then proved
their blend and depth properties allowed grouping. Duskdega already has
adaptive cloud layers, SPU triangle culling, shader compaction, tiled targets
and direct scanout (`ps3/rsx_backend.c:1912,4507,6121,52`). Check which
draws qualify and what falls back before adding another implementation.
F-Zero's failed half-resolution light experiment is a useful warning against
assuming every smaller intermediate surface saves time.

## 2. Widescreen and a true 2× HUD

The PS3 loop calls `onWide()` every frame (`patches/dusklight.patch:7989`).
The default wide layout is 808×448 centred around x=304, inside a 608×448
game frame. The RSX scales that frame to 16:9 (`ps3/reference_gx.c:170`).
The 640×480 constant in `ps3/gx_extra.cpp:148` is a separate Aurora query.
Audit callers before changing it. In particular, upstream
[`updateRenderSize`](https://github.com/TwilitRealm/dusklight/blob/77705f8/src/m_Do/m_Do_graphic.cpp#L801-L808)
can rewrite the wide width from that query. The patched loop sets JUTVideo
size directly. Log actual bounds at each screen before assuming 808 everywhere.

| Screen | Source evidence at the pinned revision | What to check on console |
|---|---|---|
| File select | `d_file_select.cpp:4265–4307` scales the root and compensates children outside GameCube mode | Slots, cursor and animated transitions |
| Collection | `d_menu_collect.cpp:167–204` has explicit Wii adjustments. `src/dusk/settings.cpp:75` defaults to Wii | Hearts and item circles retain proportions |
| Options | `d_menu_option.cpp:599–617` uses current bounds for fill and clipping | Text, clipping and selection stay together |
| HUD | `d_meter2_info.cpp:1885` updates draw parameters. `d_meter2.cpp:701,1148,1252,2203` applies user scale to life, rupees, keys and D-pad | Check action prompts, minimap and gauges separately |
| Item ring | The wide callback skips ring parameters under TARGET_PC. `d_menu_ring.cpp:794–869` uses base width for slide offsets | Verify open/close travel and circular geometry |
| Title, dialogue, map | Global projection alone gives no proof of pane coverage | Capture logos, multiline prompts, map markers and edge fades |

F-Zero's 2.25× comes from 1080/480. Its race HUD uses anchored groups and
keeps full-screen effects and mixed 3D windows separate
(`docs/native-design.md`, Integer HUD). For Duskdega at 808×448, the factors
are 2.376× and 2.411×. To reach two output pixels per layout unit use
`sx = 2 * layoutWidth / outputWidth` and
`sy = 2 * layoutHeight / outputHeight`, about 0.8417 and 0.8296.
An 8/9 multiplier leaves both axes fractional.

PlayStation prompts stand in a diamond, as in the HD edition: `Diamond` in
`ps3/button_glyphs.cpp` moves the panes of `zelda_game_image.blo` through
`J2DPane::mPlacement`, on top of the game's own positions, so its animations
and the GameCube style stay as they are. The scrollwork is `glyphs/ornament.py`.

The file select and save layouts are widened to 16:9 for the wall and the
rails. Their boxes keep the 4:3 shape (`keepShape`, also `mPlacement`). A fixed
pane scale would not do: the layouts hide boxes by animating their width to 0.

Start with life and rupees at native 1080/1080. Preserve the edge anchor,
round the group's final origin in output pixels, then apply the two factors
to offsets around that anchor. Transform clips, cursor and text together.
Preserve designed animation scales. Check texture dimensions against pane
dimensions before promising 2× texels. Offer original and 2× filtered first,
then nearest sampling for verified 1:1 art. Keep full-screen fills and
postprocessing untouched. Preserve original sizing at 720p and with a lower
internal resolution until a separate output-resolution UI pass exists.
The existing 960×540 SELECT overlay already scales 2× at 1080p.

Console testing confirmed the expanded HUD scaling. Filtered 2× is now
automatic at native 1080p. The Skip cutscene prompt scales around its
authored height. The Nintendo and Dolby startup logos, the animated
Twilight Princess logo, and the title prompt use the same rule.
Dialogs scale their window, text, icons, and choices together.
Full-screen backdrops and fades use the original projection.

The first HUD test exposes **HUD scale** under SELECT → Display. Set both
resolutions to 1080p and compare **Original** with **2x filtered** in the
same gameplay scene. It uses the current orthographic bounds, snaps the
hearts' upper-left and the rupee/key group's lower-right anchor, and
applies the same transform to the group artwork and scissor. The keys
share their parent with the rupees. The log prints the projection bounds
when this draw path first runs. Capture both settings with L3 and check
the heart rows, rupee digits and frame, and the key icon in a dungeon.
Other resolution pairs use the original layout.

The first console log confirmed the 808×448 orthographic projection and
the HUD option at 1080/1080, but the hearts did not resize. `J2DScreen`
passes its scissor setting into the pane traversal, and the HUD leaves
that setting off. The corrected draw path applies geometry scaling for
the orthographic graph and only transforms clips when scissoring is in
use. The log reports the first transformed life and rupee/key picture
with its before and after pixel dimensions.

The follow-up log had no transformed-picture lines. Its renderer entry
point was `010a4e00`, while the linked scissor-fix executable had
`010a4fd8`. The USA disc's stock layout puts the heart sprites under
`heart_n` and the rupee and key sprites under `r_k_n`, the two groups
selected by the transform. The HUD fix still needs a console run using
the executable that contains it.

## 3. Controller prompts

F-Zero maps font codes to the current pad mapping in `ps3/pad/pad.c:96–127`
and supplies mipmapped GX textures in `ps3/pad/glyphs.c`. Reuse the Kenney
Input Prompts assets and CC0 notice in `ps3/pad/glyphs/`. Its font codes
are game-specific. Duskdega's mapping in `ps3/pad.cpp` gives the following.

| GameCube | DualShock 3 |
|---|---|
| A / B | Cross / Circle |
| X / Y | Square / Triangle |
| Z | R1 |
| L / R | L2 / R2 |
| Main / C stick | Left / right stick |
| Start | Start |

The PS3 build embeds mipmapped Kenney artwork as BTI textures. The
J2D resource resolver notes which stock textures are button art, and the
dialogue renderer uses the same names for inline icons. The stock
layouts draw a button as a tinted base, a highlight and a narrow tinted
letter, so swapping the letter alone leaves a squashed glyph in a GameCube
ball. `ps3::buttonGlyphs::arrange` therefore runs once after a layout
loads. It clears the bases, gives each glyph the size of its base, removes tint and rotation, and clears the
highlights. The panes keep their names and parents, so the game's fades
and movement still apply.

SELECT → Display → **Buttons** switches between PlayStation (the default)
and GameCube prompts. Each changed picture keeps both looks, and a screen
changes over when it is next drawn, so open menus and dialogue follow at
once. Like the other overlay settings, the choice lasts until the game
closes. `opt psbuttons 0` does the same from PS3 Lab.

`cross_key_00.bti` stays stock. It is one quarter of the D-pad, drawn four
times mirrored; a complete D-pad there appears as four. The arrows and the
Items and Map labels are separate panes. The buttons keep the GameCube
arrangement round the ornament.

The title logo model includes the copyright line, so it scales about the
centre of the screen with the logo. A bottom anchor moved that line onto
PRESS START.

`tools/rpcs3.py` boots the package in RPCS3, connects to PS3 Lab, sends pad
input and commands, and saves screenshots. It checked the title, memory
card prompts, gameplay HUD, dialogue, collection, item ring and map at
1080p, and switched the last five between both styles. Letters, tutorial text, fishing, the Skip prompt and a console run
remain.

### GameCube adapter

`ps3/gcadapter.c` is melee-ps3's driver for the Wii U adapter, moved from
PSL1GHT's names to PS3DK's `cellUsbd`. `ps3/pad.cpp` merges the adapter's
first connected pad into port 0, because the game has one player: both pads
work at once and the one used last gets the rumble, which needs the
adapter's second plug. L + R + START stands for SELECT.

This port's `PADClamp` expects sticks that reach 127. A GameCube stick ends
near 100, so `ps3/gcpad.hpp` widens it to come out of that clamp with the
console's own values. `ps3/tests/gcpad_test.cpp` checks every position.

RPCS3 has no emulated adapter. A temporary build bound the driver to the
emulated Skylanders portal and replaced its reports: attach, configuration,
both pipes, the init command, input and rumble transfers worked, as did
movement, START and the menu combination. A real adapter and a PS3 remain.

## 4. Antialiasing

SELECT → Display → Antialiasing: Auto (the default), Off, 2× or 4× MSAA. The
lab command is `opt msaa n` (1 is Auto).

**Auto** takes four samples and drops to two when the RSX has no time for
them. Time stamps around each picture's commands give the RSX's time, read a
frame or two later (`pace_measure`, `load_step`). Two pictures have to fit in
33.3 ms.

* Over 14.6 ms a picture, or on the way there by the rise over the last
  frame, four samples become two at once.
* If a picture still takes over 14.6 ms with two samples, the effects are cut
  back (`load_cuts`): level 1 less anisotropy, 2 (over 15.4 ms) also half of the
  heat-haze sprites and no blur behind a target. The next level follows after 0.8 s, or two frames over 15.8 ms.
* Everything returns, the effects first, after 2 s in which the picture takes
  less than 13 to 13.6 ms. The wait doubles each time it does not last. How much more
  four samples take is measured at the changes themselves.
* The number of samples is part of a recorded frame, so it changes with a new
  recording. The tiles and ZCull change when that recording goes to the RSX,
  which is nearly idle by then.
* The log has a `backend: load:` line every 4 s. After a picture over 16.6 ms
  a few are timed by stage (`lab: heavy picture`), at most every 10 s.

`opt loadadd <us>` pretends that each picture takes longer, to try this in
RPCS3.

**Anisotropic filtering** (`draw_aniso`, `opt aniso n`) is 16× for textures
with smaller levels, 4× for draws one sees through (blended, no depth
written). Units that an indirect texture bends keep the game's own, and
copies of the screen have one level, so heat haze and water copies cost
nothing more. F-Zero measured 0.2 to 0.6 ms for it at 1080p.

**Why not MLAA.** F-Zero smooths its 3D on four SPEs from a copy in main
memory. Duskdega does not have the room or the time for that:

* About 10 MB of main memory is free in play. One 1920×1088 picture takes
  8.0 MB, before the edge bits and the workers' buffers.
* Twin frames make two pictures from each of the game's. Both would need the
  copy and the smoothing, 60 times a second, and the HUD is inside the same
  recorded command stream.
* F-Zero shows its 3D one picture late. Here that would put Link and the
  target cursor out of step with the HUD.

**How MSAA works** (`ps3/rsx_backend.c`, `aa`):

* The EFB is memory of its own, two samples side by side in each pixel, or
  two rows of two: 40 MiB of colour and 40 MiB of depth, tiled and
  compressed. About 120 MB of the RSX's memory was free before it. It is made
  once at the largest size and stays. If that leaves less than 40 MiB for
  textures, there are two samples at most, and none if those do not fit.
* Colour copies of the EFB (shadows, bloom, heat haze) read the mean of the
  samples with one filtered read. Depth copies read the first sample,
  and so does the map: its picture (`GX_CTF_R8`) holds palette numbers, and
  the mean of two numbers is a third colour.
* The finished picture is resolved straight into the scanout buffer that is
  shown, so scanout and Twin both stay. The Twin SPU redirects only that
  resolve. Both pictures of a pair are drawn in the same samples, one after
  the other.
* The HUD is drawn with equal samples and stays as sharp as before.
* Edges cut out by alpha (leaves, grass, fences) are not smoothed. That
  needs alpha to coverage.

* In RPCS3 the picture looks half a pixel softer sideways, and its last
  column is half as bright. RPCS3 filters MSAA textures half a pixel off:
  with the read moved by -0.5, -0.25, 0 and +0.25 pixels, the undrawn next
  column took 0, 25, 50 and 75% of the last one. With -0.5 that column was
  whole, so both of its samples are drawn. The read stays at the pixel's
  middle, as in F-Zero on the PS3. Look at the right edge on a console.

Checked in RPCS3 with it on: Ordon, Hyrule Field, the Goron Mines, the
Forest Temple, the Collection screen, all three internal resolutions, and
switching while playing.

**On a PS3** 2× held 59.9 fps at 1080p in most of Hyrule Field, with heavy
views at 52 to 59.5 fps. The costs of 4×, of the filtering and of each stage
in those views are not known yet: the log's new lines are to tell.

**The final pass** (`final_pass` in `ps3/rsx_backend.c`,
`ps3/shaders/final.inc`). With MSAA on, one Cg program reads the samples of the
finished 3D picture and adds the tint and the bloom while it writes the
display buffer. Before, these were a blend over all samples and a resolve
after the HUD. The HUD is then drawn in the display buffer with one sample,
and its 3D models (the Collection screen) are no longer smoothed. PS3DK's
`rsx-cg-compiler` builds the program; `cg_load` reads its container. Lab:
`opt final 0` is the old way. In RPCS3 the mean colours of both ways agree
within the scenes' own movement in Hyrule Field, the Goron Mines and the
Palace of Twilight (the one with a tint).

**The minimap and the shadow maps** are drawn in the scratch picture, one
sample a pixel (`opt side 0`: in the EFB). It has 7/8 of the EFB's lines: a
shadow map takes about 930 at 1080p.

**What a PS3 log from 31 December 2026 showed** (1080p, 2x): 16 to 18 ms a
picture in heavy views of Hyrule Field, over the 16.7 there are. Of that the
minimap took 1.0 ms, the shadow maps 1.1, each of two half-size copies of the
screen 1.1, the bloom's last blend 0.8 to 1.0 and the camera's motion blur up
to 1.4. The motion blur is now left out at load level 2, outside cutscenes.

The first copy must stay. Left out at load level 2, the water and the heat haze
read the copy of the picture before, which has them in it already: they grew
over themselves into smears and white. The next log showed the rest: the
minimap 0.87 ms, the shadow maps 0.51 to 0.67, and the final pass 1.95, with
the resolve in it.

The log after that had the worst place so far: swimming in the fishing pond
(F_SP127), 44 fps, 20 to 22.6 ms a picture at level 2. The two passes with the
water took 5.0 and 2.2 ms, the ground 3.9, the bent water 1.1. Drawing the 3D
picture smaller under load was tried and rejected: the work itself has to
shrink.

What the pixel programs did for nothing, and no longer do (2026-12-31):

- **Fog.** The curve was made in every pixel. The RSX's fog unit now makes it
  (`dev_fog`): no instructions for linear, exponential and reversed fog, two for
  the squared curves. Below 0 the reversed curve ends at 0, not at 1/256.
- **Alpha nothing reads.** Solid and multiplied draws made one all the same
  (`alpha_unused`, `tev_prune`). Colours and texels nothing reads go too.
- **Two-compare alpha tests.** The pond's glints cover all the water and spent
  12 of 24 instructions on "100 or less, or 240 or more". Their alpha is never
  under 191, so the RSX's own test does (`alpha_least`). A range that does need
  the program takes 5 instructions, not 12.
- **Stages without a texel.** Vertex colours and constants give the same per
  vertex: the vertex program makes them (`tev_vertex`).
- **Refraction.** Two multiply-adds for the offset, not two dot products and an
  add; no clamp after the half of two values within 0 to 1.

The four water layers went from 7, 23, 29 and 12 instructions (with their
constants) to 6, 12, 10 and 9, the ground from 11 to 9. `prog_test` compares all of it with
the reference. On the PS3 (2x, 1080p) Hyrule Field then averages 13.5 to 16.8 ms
a picture, mostly 59 to 60 fps. Swimming in the fishing pond still takes 19 to
21 ms (44 to 52 fps). A heavy picture's log now also lists the draws of its
longest stage ("heavy draw").

What was left of the GameCube's way to the screen in that log, and went next
(looks checked in RPCS3, time on the PS3 not measured yet):

- **The screen copy after the particles** (1.1 ms). In most scenes only the
  glow read it, to threshold it at half size and copy that to a quarter.
  `bright_pass` goes from the picture to the quarter size in one pass.
- **Screen copies in advance.** The painter marks them (`GXPs3Mark(13)`) and
  the first draw that reads one makes it (`copy_late`). The Palace of Twilight
  made three a picture for nobody. What is still made reads every second line.
  A copy left out altogether is wrong only if something reads it: the water did.
- **The pond's murk** (2.7 ms). A hundred soft squares below the surface, each
  whole. Now fifty, each with the strength of two, cut to the part their
  picture shows (`dKyr_mud_draw`).

The next PS3 log corrected one of these: `bright_pass` straight from the
multisampled picture takes 2.0 ms, more than the half-size copy (1.1 ms) it
saved. It reads that copy now. `opt bright 2` is the direct way.

**Trees.** The path from Ordon's spring ran at 53 fps, 18 ms a picture, slower
than Hyrule Field. 7.9 ms went to the level's solid stage and 4.4 of those to two
draws of leaves (15,032 and 10,967 vertices), which put only 0.3 and 0.2 million
pixels on the screen. The culling SPU took lists of 8,704 vertices at most, so
the largest foliage was never culled or sorted. Such lists go in parts now
(`cull_split`). The two draws, timed on the PS3 in turn:

| Way | Small list | Large list |
| --- | --- | --- |
| as ever | 12.84 ms | 14.81 ms |
| nearest first | 12.78 ms | 14.64 ms |
| depth first, then colours | 12.81 ms | 15.78 ms |
| both | 12.84 ms | 15.64 ms |

(Times from the start of the picture to the end of the draw.) So cut-outs are
sorted like solid lists, and the second pass is gone. The path went from 18.0 to
17.1 ms, 53 to 57 fps. Under load, leaves also keep the game's own anisotropy.

**Copies for readers out of sight.** The first screen copy of a picture (1.1 ms)
is for water and for the shimmer sprites. On the forest path the water is behind
the hill, and by Hyrule Field's entrance no shimmer sprite puts a pixel on the
screen, but the copy was made all the same. The pixels of its readers are counted
now (`reader`), and after six pictures without any the copy is left out. A
reader that comes into view uses the glow's copy of the picture before until its
pixels are known, three pictures later. `opt copyhide 0` makes every copy again.
In front of the twilight wall both copies have a use: the shimmer sprites read
the first, the glow the second. RPCS3 shows the water right after turning from
the pond and back; the gain is not yet timed on the PS3.

**Tried and removed: leaves and haze by distance.** Dropping far leaves and haze
sprites under load took the forest path's solid stage from 7.5 to between 2.9 and
4.4 ms on the PS3 (the cheaper filtering of leaves is in that too), but leaves jumped
into view. Shrinking them instead looked right and left out only 15% of the
triangles, not 37%. Water also went wrong on the PS3 with it; the cause was not
found. Commits e35ad35 and ee7ce2c have both versions.

**Four samples never ran on the PS3.** The two 40 MiB buffers fit, but the 40 MiB
kept for textures then do not, by at least 0.9 MiB ("no local memory for
41943040 bytes" in the log). They would also need a picture of about 10 ms.

**Water, one draw less.** Nothing mirrors the scene for a reflection: the
fishing pond has an upside-down copy of its landscape modelled below the water,
and Hyrule Field, Lake Hylia and Ordon have none. What costs is the surface, up
to four layers over the same pixels: the bed, the murk, the shine (`MA09`, which
multiplies) and the bent picture (`MA02`, a copy of the screen that hides all
below it).

- **The shine did nothing.** Its glints come from a TEV compare, which the
  backend did not have, so it multiplied the whole surface by 1. The compare
  (`GX_TEV_COMP_R8_GT`) is now drawn: water has its glints, and is a little
  darker between them. Other compares are still left out; one in the temples is
  logged ("a TEV compare stage").
- **Shine and bent picture are one draw**, with blending off
  (`J3DPacket.cpp`): the shine waits for the picture's turn and has it as a
  third stage. Only where the two surfaces have the same extent and the picture
  is opaque, so rooms with a see-through picture (Forest Temple) keep two.
- **The murk stays a draw of its own.** Ripples and heat haze read the same copy
  later, and need the murk in it. The copy no longer has the shine.

**The shine is off by default** (SELECT → Display → Water shine, `opt shine`). The
compare gives each texel all or nothing: soft enough at 448 lines, hard-edged
patches at 1080. At the pond on a PS3 a picture takes 16.8 to 16.9 ms without it
and 17.9 to 18.1 ms with it. Without it the bent picture goes alone, not mixed
either. The lab's `opt water 0` draws the layers apart.

**Memory that ran out.** A PS3 session with many warps ended in `std::bad_alloc`
while a screenshot was saved, with 76 KiB left in the runtime heap and 1.2 MB in
the system. Three causes:

- The minimap's kept rooms were marked free when the scene changed, but their
  memory stayed, about 250 KB a warp in Hyrule Field. It is freed now, and all
  rooms together take 2 MB at most (`d_map_path.cpp`).
- `J3DTexture` has arrays outside the heap that holds it, and most heaps go away
  without destructors: about 16 KB a warp. They are freed with the heap
  (`J3DTexture.cpp`, `JKRHeap::destroy`).
- A screenshot took 6 MB at once. It is written a few rows at a time, straight
  from the picture; the game waits for it.

In RPCS3, warping to Hyrule Field again and again now keeps the same amount.

**Layers in the warp menu.** Only those the room has objects for
(`ps3/warp_layers.hpp`, read from the disc): room 0 of Hyrule Field has 0, 5, 6
and 8, and any other number loads the same empty field.

**The glow had an outline at 1080p.** The game spreads what is bright with seven
reads on a ring of fixed size. At 448 lines the reads lie 1.5 texels apart from
the middle and melt together; in copies scaled for 1080p they were separate
images, seen as a halo with an edge around Link. The glow's pictures are now half
as sharp (240x135 and 120x68), and the second pass reads a ring twice as wide and
counts for more, so the glow fades out. It fills fewer pixels than before.
`opt glow 0` brings the old one back. Time on the PS3 not measured yet.

Next: the last 0.3 ms at the pond, the leaves (4.3 ms), the final pass (2 ms) and the minimap (0.7
to 0.9 ms).

## 5. Custom package artwork

`ps3/CMakeLists.txt` passes the supplied `ps3/pkg/ICON0.png` to
`ps3_add_pkg(...)`. The source path matches the tracked filename on
case-sensitive hosts. [PS3DK v0.28.8](https://github.com/FirebirdTA01/PS3DK/blob/v0.28.8/cmake/ps3-self.cmake#L1609-L1679)
stages the icon at `build-ps3-rsx/pkg/ICON0.PNG` and tracks it as a dependency.

The title screen leaves the installed icon alone. The explicit lab command
`iconmake` still replaces it with a disc-derived logo and keeps a one-time
backup as `ICON0_SDK.PNG`. Use `titledump` to inspect the generated artwork
without touching the installed icon.

The PKG built with PS3DK v0.39.0 under Ubuntu WSL, and the staged icon
matched the source byte for byte. The user confirmed that the installed
artwork displays on a PS3.

## 6. SELECT menu

`ps3/debug_menu.cpp` holds the pages (Display, Debug, Debug → Warp) and
`ps3/menu_art.cpp` their look: the Options screen's frame, bracket and value
fields on the 960×540 overlay. Its pictures come from `/res/Layout/optres.arc`
and its lettering, Rodan spaced as in the file select's prompts, from
`/res/Fontus/fontres.arc`.
Both are read once, when the overlay first shows something. Without them it
falls back to plain fills and the Terminus font. The game's own `shot` leaves
the overlay out. Use the `window:` step of `tools/rpcs3.py` to see it.

The overlay used to be one picture over the whole screen: the RSX mixed all of
its two million pixels into every picture shown, even for the FPS counter alone,
and each new frame rate painted and copied the whole canvas again. Now:

- Only the parts that show something are copied and drawn: the counter is under
  1% of the screen, the menu half of it.
- The menu's window is opaque, so only its shadow is mixed.
- The counter and the messages change without repainting the menu.

Each block of the log says `overlay: not shown`, or on how many pictures it was,
the menu on how many, how much of the screen it covered and its RSX time. That
time is not in "RSX pictures timed", nor in what antialiasing and effects adapt
to, but it does count against 60 fps. RPCS3's value for it means nothing.

## 7. Memory

The process has 213 MB. Until January 2027 about 6 MB of it was left in play, though
the GameCube ran the game in 24 MB and 16 MB of ARAM. The lab command `heaps`
prints what each heap of the game holds. The waste was in sizes taken from the
PC version, which allows for 64-bit pointers and for replaced models:

| | Was | Used | Now |
|---|---|---|---|
| Arena, never claimed by any heap | 17.8 MB | 0 | 3 MB |
| System and Zelda heap | 32 MB | 7 MB | 18 MB |
| Link's archive heap (20 times the GameCube's) | 12.7 MB | 0.65 MB | 1.3 MB |
| Game heap, without Link's archive heap | 17.1 MB | 7 MB | 16.7 MB |
| Copies of the screen (they live in the RSX's memory) | 6 MB | 0.3 MB | 2 MB |
| Room to decode textures of 1024�1024 | 9.3 MB | 2.4 MB | grows from 2.4 MB |
| Table of a lab option (`watch`) | 3.4 MB | 0 | made on use |

The arena went from 98 to 58 MB. The log has a line `heap: least free in the �
heap` whenever one of the four large heaps has less left than ever, so the sizes
can be judged by what play needs.

Of the RSX's memory 40 MB was held back for textures before four samples a pixel
were allowed, and four samples missed that by a little. Textures and copies have
taken 22 MB at most: 32 MB is held back now, and four samples fit at 1080p.
The display's depth buffer (8.4 MB) is gone: nothing tested or wrote it. When a
texture still finds no room, copies of the screen that no draw has read for a
second go, the oldest first; they used to stay for good.
The fragment programs share one block of 1 MB: each in its own, they lay between
the textures for good, and the START menu's picture of the screen (7.9 MB) found
no room in one piece although enough was free.

## 8. Water

The shine (materials `MA09`) lets two patterns of noise drift over each other.
Where one is brighter than the other the water glints. Two things made it blocky
at 1080p:

- The smaller levels of the noise are pictures of their own, with fewer glints
  the further away. The GameCube chose the level for 448 lines. With 1080 the
  levels came 1.3 steps too late, so the glints were too small and too many.
  Dusklight on a PC finds such textures by comparing the levels (aurora's
  `arb_mip_check`) and moves the choice: `tex_painted` does the same. It applies
  to every texture, not only water's, and those have no more anisotropy than
  the game asked for.
- The comparison is all or nothing, and no antialiasing reaches inside a surface.
  It now fades in over 128 shades. That is the same number of instructions: the
  RSX doubles a result for free. Dusklight on a PC keeps the hard edge.

`opt glint` (1 the fade, 2 the levels, 3 both) compares them in the lab.

## 9. When the picture stands still

The scratch picture (minimap, shadows, glow) has memory for 1120 lines at 1080p,
but was given the EFB's height, 1273. Passes that clear the whole target wrote 153
lines beyond it, three times a frame. Right behind it lay an entry of the RSX
allocator's list of free blocks, which the allocator keeps in the RSX's own memory.
The next allocation that came to that entry crashed (seen in RPCS3 on START) or
could go round for ever. That fits a freeze on a PS3 in Ordon on 2 January 2027:
the GP thread did not come back, the RSX was idle and memory was free. The target
is now as high as its memory. A pattern written behind it stayed whole through the
pond, Ordon and the menu, and was overwritten at once without the limit.

A wait for an SPU job had no limit. After 50 ms all SPUs of the queue are now
woken again (`waking the SPUs`), and after a second the job counts as lost: the
queue is given up and its work goes to the PPU until its jobs are done after all. If the main loop stands still for
3 s, lines beginning `STALL:` say where each thread and queue is.
