# Research guide

![The phase-space workspace showing the vertical distribution of stellar particles](phase.png)

## Follow one galaxy

Start `out\Release\SpiralWake.exe`. The prograde flyby contains 150,000 stellar particles. The companion is a moving dark halo, so it is invisible in this view. Let the clock advance to about 400 Myr. Press **R** to open the research workspace. Pause with **Space**, then use the following views.

- **Kinematics** shows the difference between radial velocities measured around whole rings and within local sectors. Watch how much of the broadening disappears after subtracting the local flows.
- **Phase space** defaults to height versus vertical velocity in an annulus centered at 8 kpc. Change the radius and angular window, or choose another pair of coordinates. Shift-click a bin to select a nearby particle. Log scaling applies before the optional boxcar background subtraction. Small samples can look structured by chance.
- **Spiral structure** shows the selected harmonic, its pitch and pattern speed. The time history and temporal spectrum fill as additional samples arrive. The plot uses actual sample times. The GUI samples on wall-clock intervals and can miss rapid phase changes. Use the runner for reproducible time sampling.
- **Migration** maps the initial guiding radius to the current estimate. Each row represents material starting at one radius. The diagonal is unchanged. Bright regions away from it indicate a change in angular momentum or in the background potential.
- **Dark halo** gives the separation and halo response. Select a live model for this experiment. The two residual palettes compare halo structure centered on the primary disk and on the displaced inner halo. Both subtract the azimuthal average at the current time.
- **Star tracker** follows a particle selected by shift-clicking in the main viewport or the phase plot. Pause before selecting for an accurate match. **Follow my neighborhood** selects nearby members of the same tagged group. The viewer shows up to 2,048 neighbors, with trails for the first 32. Very large displays use a deterministic sample of up to 300,000 particles for picking and phase plots.

Use **View** for side-by-side color modes, perspective, orbit and GPU controls. The recorded comparison uses the same camera for both runs. **H** hides the GUI, **F** fits the scene, **F11** toggles fullscreen, **F12** saves a BMP next to the executable. The blue to orange scale represents the physical quantity named on the legend. Sparse or missing color values appear dim.

The original presets keep their zero-based IDs 0–6. Presets 7–21 add grand-design and flocculent disks, bar and buckling candidates, inclined, ring and polar encounters, a phase-spiral experiment, a live Magellanic analogue, a disrupting Plummer satellite, opposing thin and thick disks, a triple encounter, a perturbation and a multicomponent Milky Way analogue. These are initial conditions for investigations. The names describe the phenomena to look for, without guaranteeing their formation. They have not been fitted to individual observed galaxies.

## Run a campaign

Use the **Queue** tab to choose one of the JSON files under `experiments`, inspect its resource estimate, and add it to the waiting list. Queue entries and basic workspace settings persist beside the executable. The viewer pauses interactive evolution before starting a campaign. For a standalone study, use PowerShell from the repository root.

```powershell
$runner = '.\out\Release\SpiralWakeRunner.exe'
& $runner plan experiments\migration.json
& $runner sweep experiments\pilot.json results\pilot --duty 50 --vram 24
& $runner analyze results\pilot
& $runner compare results\pilot\run-0001 results\pilot\run-0002
```

The first command estimates resources without starting simulations. Run a custom setup saved from **Files** with `run setup.json results\custom`. A single setup uses the default 500 Myr duration. To customize the duration or sampling, embed the entire saved JSON document as the `scene` property of a campaign case instead of a preset.

A new campaign requires an empty destination. A campaign takes the simulation lock for its lifetime. Pause from the GUI or press Ctrl+C in a runner console. To pause a background runner from another process, create an empty file named `pause` in the output directory and remove that file before resuming. Resume with `& $runner resume results\pilot --duty 50`. Resuming uses the campaign definition copied into the results directory. It skips completed runs, rolls back unfinished intervals and restarts from the latest committed tick. Keep the definition and the initial conditions unchanged. Recovery is exact only with the same numerical configuration, build and hardware. Unsaved work since the checkpoint is recomputed.

### Campaign definitions

On resume the runner compares the settings in `campaign.json` with the original `definition.json`. You can raise `storageGiB` in `campaign.json` after pausing. Use a fresh directory for changes to physics or sampling intervals.

Each campaign contains a version, physical duration in Myr and an array of cases. A case can override the campaign defaults. The runner enumerates the Cartesian product of arrays in its grid. Use separate cases for controls to avoid repeating them for every satellite mass.

| File | Cases | Question |
|---|---:|---|
| pilot | 3 | How do isolated, prograde and retrograde disks differ after 500 Myr? |
| migration | 105 | Does a stronger tidal spiral predict more heating or migration? |
| snail | 16 | Does a vertical disturbance generate a winding pattern in z and vz? |
| wake | 14 | How does a responsive halo affect the passage? |
| spirals | 30 | Do spiral modes depend on sampling, stability or the halo? |
| bars | 6 | Does a flyby change the evolution of a bar over 4 Gyr? |
| butterfly | 9 | How do small perturbations affect particle and morphological divergence? |
| archaeology | 72 | Can encounter parameters be recovered in a held-out realization? |
| profiles | 12 | Does the initial halo profile affect the stellar response? |
| convergence | 67 | How sensitive are the observables to numerical settings? |

- The dimensions `preset`, `live`, `resolution`, `seed`, `count`, `dark`, `q`, `haloScale`, `profile`, `epsilon`, `theta`, `dt` and `perturb` set the preset, primary model or numerical configuration. Resolution IDs 0 through 5 follow the GUI from Preview to Extreme. The perturbation displaces one particle in x, in kpc.
- The companion dimensions are `ratio` (halo mass relative to the host), `inclination` in degrees, `pericenter` in kpc, `excess` and `crossingSpeed` in km/s. The editor's signed excess represents twice the approximate relative orbital energy as a signed squared speed. The encounter estimate uses a spherical approximation. Measure the realized closest approach from the output.
- Durations and intervals must be integral numbers of steps. Defaults are conservation every 1 Myr, science and trajectories every 5 Myr, replay every 25 Myr and recovery every 100 Myr. Checkpoints must be aligned with the science interval. Set `samples` and `tracks` to zero to disable the respective samples. Set `full` to true for a restartable state at every replay interval.
- `storageGiB` defaults to 32. The runner estimates disk demand up front and checks headroom between runs and checkpoints. The budget excludes the separately cached equilibrium models. Storage estimates and the cooperative duty cycle are approximate. Do not fill the output drive.
- Open `report.html` locally for interactive time series. Click a row to select a run or Shift-click to compare. For grids with two or more inputs besides the seed, the heatmap averages selected runs at each pair of values. Other parameters can vary within a cell.
- Summary, paired and statistics CSVs provide measured peaks, integrated response, terminal values, seed-level percentiles and 2,000-resample bootstrap intervals where multiple seeds are present. Small ensembles are exploratory. The `convergence.csv` table compares cases at a common end time and seed that differ in one numerical input, using the highest particle count or smallest numerical scale in each matching group. Archaeology adds a nearest-snapshot comparison across seeds. Butterfly runs add position differences tracked by ID and a change in the two-arm signal.

## Files and playback

Every run directory contains a manifest, progress journal, conservation history, measurements, HDF5 archives, reduced frames and up to two rotating recovery files. The manifest records the GPU, build revision, scene and a fingerprint of initial coordinates, velocities and halos. The revision identifies the Git base used at build time. It does not capture uncommitted edits.

- Each `science-*.h5` covers a completed recovery interval. Groups are named by simulated Myr. Files contain a JSON descriptor, radial profiles, velocity sectors, complex-mode diagnostics, a migration matrix, cumulative net mass transported through each radial boundary and sampled trajectories. Trajectory rows give x, y, z, mass, vx, vy, vz and the signed galaxy tag. Stable IDs index the original unsorted particle arrays. Position is in kpc, mass in units of 10 billion solar masses and raw velocity in units of 207.386 km/s. Reported disk and halo angular momenta use the simulation mass unit times kpc km/s. Conservation CSV uses raw simulation units.
- For playback choose **Files → Open replay** and select a `.swr` frame. Choose **Pair second run** for another recording with matching times and frame count. Scrub, play backward or set a bookmark. Replays store sampled positions and velocities. They support density, speed and component colors. They cannot resume physics.
- For exact branching choose **Resume checkpoint** and load a `.swk`. The latest slot is in `progress.json`. Original v1 checkpoints and cached models remain readable. Old saves lack birth information, so birth-dependent quantities are unavailable.
- To capture a specific checkpoint or render an image sequence, replace the example slot with the desired file.

```powershell
Start-Process .\out\Release\SpiralWake.exe -Wait -WindowStyle Hidden -ArgumentList '--capture results/pilot/run-0001/0.swk 0 out/workspace.bmp lab - 1'
Start-Process .\out\Release\SpiralWake.exe -Wait -WindowStyle Hidden -ArgumentList '--sequence 1 400 out/frames'
```

The first command captures the phase-space workspace. The six pages have indices 0–5. The second writes a 1920×1080 BMP every fourth integration step, starting after step one. Use a fresh output directory.

## Physical interpretation

For a selected disk the center and bulk velocity come from successively smaller apertures, ending at one initial disk scale radius. The angular momentum inside three scale radii defines the instantaneous disk normal. Diagnostics target the primary thin disk, and the traditional **Analysis** tab retains its initial-plane, whole-component measurements. Avoid treating either definition as unique after severe tidal disruption.

For the primary disk the diagnostic grid has 32 rings spanning six scale radii and 24 angular sectors. The radial spread around the ring mean includes organized motion. The local estimate removes each sector mean, corrects for finite weighted counts, and combines residual variances by mass over rings 4–16. Streaming is the square root of the nonnegative variance difference. Sub-resolution flows can remain. Compare late-time residuals to an isolated control before interpreting them as heating.

The rotation estimate uses the mean inward gravitational acceleration, with Vc² = −R〈aR〉. The epicyclic estimate uses κ² = 2 Ω (Ω + dVc/dR). Stellar Q = σR κ / (3.36 G Σ) is a thin-disk approximation. The guiding radius solves Rg Vc(Rg) = |Lz|. Nonmonotonic or poorly sampled curves can leave it undefined. Inspect the coverage fraction. Changes in the potential or frame can change Rg even without permanent migration.

For harmonic m the complex coefficient is the mass-weighted mean of exp(i m φ). A2 is the mean magnitude in outer rings 11–26 weighted by mass. Phase is suppressed below 3/√N. Pattern speeds use phase differences modulo 2π/m. Undersampling may alias fast patterns. The bar candidate requires several adjacent rings and repeated measurements with phase coherence. Tidal distortions can still mimic a bar. The orbital energy, bound fraction, bending and halo responses are proxies. The wake maps compare against the current annular mean, so they are sensitive to the chosen reference frame.

The auxiliary stellar components enter the same iterated AGAMA potential. Analytic smooth halos use a translating Hernquist potential. Cored and truncated NFW halos use sampled live particles. The profile sweep matches approximate enclosed halo mass at 8 kpc before the disk response. Recheck the achieved rotation curves. Star particles are population samples. Age and metallicity tags are passive, with no stellar evolution, gas, cooling, feedback or cosmological expansion.

## Numerical choices

Keep the reference leapfrog and per-target tree for new research. The cooperative tree shares traversal decisions across a warp. Adaptive opening tightens force acceptance using each target's previous acceleration. The compensated integrator stores roundoff residuals. The optional block integrator assigns power-of-two kick intervals, drifts all particles on the finest grid and currently recomputes the full force field on every substep. It can cost more than the fixed-step reference. Validate it independently for each workload. Distinct dark softening uses the larger pair length, with conservative cell opening. CUDA Graphs are optional.

Start with the 150,000-particle interactive profile and 50% duty when sharing a GPU. The machine-code test checks the CUDA library for double-precision arithmetic. AGAMA uses CPU-native precision and some host statistics accumulate in higher precision. The 32-million-particle validation ceiling is a safety bound. Large interactive science samples also consume host memory and incur transfer latency. Resolution, timestep, halo particle mass and softening checks are necessary before interpreting any claimed effect.
